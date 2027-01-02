// SPDX-License-Identifier: GPL-3.0-only
// Full character select for online rooms, File #1 (REO_ONLINE_CHARACTER_SELECT=0 disables).
//
// Creating a room (RULE screen) and entering one both picked the character on a single
// row, one entry per left/right press, out of up to 152 choices (8 characters with their
// unlocked costumes and every unlocked NPC). Here that row is gone and the confirm button
// reads "Character Select": it opens the single-player character select (portraits,
// costumes with up/down, the extra slot with the NPCs), and OK there continues the
// original flow (create the room / enter it) with that character.
//
// Network overlay (BIN/3.DAT, runtime id 4, base 570000), room context 6D8DB0:
//   +4 chosen entry (half), +6 scenario, +A entry count, +E frontend phase (2 enter,
//   3 create), +F step, +10 substep, +11 view, +1A + 4 * i entries {kind (0 character,
//   1 NPC), costume, id} built by 5D1AD0 from the unlock bits at 31FB64 / 31FB6C,
//   +8DF RULE field (0 title, 1 password, 2-7 rules, 8 scenario, 9 character, A finish),
//   +8E0 enter-room field (0 character, 1 Enter Room), +2E34 + 3B0 * i the four members
//   (+24 their payload: +C8 id, +CA kind).
//   - RULE fields 5CCDB0 (step 2): confirm on A moves to step 3 (5CD020, then 5CD220
//     publishes entry +4). Navigation 5CD420(new, old) now skips field 9.
//   - Enter room 5CDCE0 (step 1): confirm on field 1 moves to step 2. Field 1 is kept.
//     A choice equivalent to a member's (5CDF10: same id, or an NPC whose base
//     character, 3898E0 table +2, matches) is refused with the back sound.
//   - Both views (5D01F0 modes 0-2, drawn by 5D0610 / 5D1330) draw the panel sprite 46
//     (chain at 61A640, 20-byte pieces, byte 0 = more pieces follow): pieces 12-15 are the
//     character row's box; piece 11 now ends the chain. Text at y 152 (label and name)
//     is not drawn; the button text at y 16E is replaced. The character icon (5D0D30,
//     record type 1) is hidden.
// Single-player character select (BIN/1.DAT, runtime id 2, same base): workspace
// *(32442C) (8570 bytes), set up by 581740 (textures 4200-421B from select.tex, loaded
// and unpacked in the load buffer *(32440C), then copied to the texture heap) and
// 581820; 584D90(param, workspace) runs one update in state 9 (workspace +4): OK leaves
// state 10 with 316688 character, 31668C costume, 316690 NPC id (+1), Back leaves state 8.
// Input: workspace +8/+A/+C (324218, 324210, 324228 | +A), as its controller 582230 does.
//
// Both overlays load at 570000, so overlay 2 cannot be loaded while overlay 4 runs the
// lobby. Its image (570000-5D4900 with bss) is copied right after the game loads it
// (title menu), and while a selection runs it sits in the network overlay's code bytes
// (570080-60A180: the recompiled code never reads them; the only gap holding words,
// 5A15B8-5A15D0, is code too). The runtime resolves the slot as overlay 2 only on this
// thread and only during those calls (ps2SetThreadOverlayOverride): interrupt, alarm and
// RPC workers keep seeing the network overlay. Its workspace is its own (5D8000, in those
// code bytes too): the block *(32442C) points to holds lobby data in the lobby, so the
// pointer is switched only during the selection's calls. What the selection touches is
// restored when it ends: those code bytes, the setup block 316680-3166C0 and the part of
// the load buffer that select.tex used (the lobby keeps data there; textures are copied
// to the heap when registered, so it is restored right after loading them).
// Around it, as the network overlay's own selection (5F4AA0, 5F10D0, 5F1300) does: the
// overlay records are cleared (574DD0), lobby movie stopped (37B2F0), channel 0 released
// (576610), "start" sound bank (1D3BA0) and font 6 (1B4AB0); afterwards font 7, the
// s02_com/lobby banks (1D4C00), lobby movie (37B260), lobby music (5765C0(3D)) and the
// view (5D01F0) come back. Network traffic keeps running: only the RULE / enter-room
// input handler is replaced while the selection is open.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "recomp/overrides/reo_overlay_strings.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

void ps2SetThreadOverlayOverride(uint32_t base, uint32_t overlayId);   // ps2_runtime.cpp (SDK patch 0137)

void sub_001A95A0_0x1a95a0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001984D0_0x1984d0(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00587D50_0x587d50(uint8_t*, R5900Context*, PS2Runtime*);
void o1_00584D90_0x584d90(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005CCDB0_0x5ccdb0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005CD420_0x5cd420(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005CDCE0_0x5cdce0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005F60B0_0x5f60b0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005D0610_0x5d0610(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005D1330_0x5d1330(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005D0D30_0x5d0d30(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005F3A40_0x5f3a40(uint8_t*, R5900Context*, PS2Runtime*);

namespace reo_online_character_select {
namespace {
constexpr uint32_t RamBytes = 0x02000000;
constexpr uint32_t OverlayBase = 0x570000, OverlayMagic = 0x336F574D;
constexpr uint32_t SelectOverlay = 2, NetworkOverlay = 4;
constexpr uint32_t SubOverlayBase = 0x370000, SubOverlay = 1;   // o0: movies, used by both
constexpr uint32_t ImageHeader = 0x80, ImageEnd = 0x5D4900;    // overlay 2 with its bss
constexpr uint32_t NetworkCodeEnd = 0x60A180;
constexpr uint32_t Scratch = 0x600000;                         // network overlay code bytes
constexpr uint32_t LabelAddress = Scratch, ParamAddress = Scratch + 0x40;
constexpr char Label[] = "Character Select";
constexpr int32_t LabelX = 320 - int32_t(sizeof(Label) - 1) * 9 / 2;   // 9 px per glyph

constexpr uint32_t Room = 0x6D8DB0;
constexpr uint32_t RoomChoice = 0x4, RoomScenario = 0x6, RoomCount = 0xA, RoomPhase = 0xE,
    RoomStep = 0xF, RoomSub = 0x10, RoomView = 0x11, RoomEntries = 0x1A, RoomField = 0x8DF,
    RoomEnterField = 0x8E0, RoomMembers = 0x2E34, MemberStride = 0x3B0, MemberPayload = 0x24;
constexpr uint8_t FieldCharacter = 9, FieldFinish = 0xA;
constexpr uint32_t PanelPieceAddress = 0x61A71C;   // sprite 46, piece 11 (scenario box end)
constexpr uint8_t PanelPiece[8] = {0x01, 0x03, 0x00, 0x00, 0x48, 0x02, 0x30, 0x01};
constexpr uint32_t CharacterLabel = 0x624F68, RowY = 0x152, ButtonY = 0x16E,
    CharacterNameX = 0x148, FinishX = 0x125, EnterX = 0x113;
constexpr uint32_t NpcTable = 0x3898E0;            // 12-byte entries, half +0 id - 1, byte +2 base

constexpr uint32_t WorkspacePointer = 0x32442C, LoadBufferPointer = 0x32440C;
constexpr uint32_t WorkspaceBytes = 0x8570, LoadBufferUsed = 0x2FF000;   // below the lobby browser work
// The selection's own workspace, in the network overlay's code bytes after the image: the
// block *(32442C) points to (allocated at boot) holds lobby data while the lobby runs
// (v42/v43: the texture handles written there were garbage two updates later).
constexpr uint32_t SelectWorkspace = 0x5D8000, CopiedEnd = SelectWorkspace + WorkspaceBytes;
constexpr uint32_t SetupBlock = 0x316680, SetupBytes = 0x40;
constexpr uint32_t SetupScenario = 0x316686, SetupCharacter = 0x316688, SetupCostume = 0x31668C,
    SetupNpc = 0x316690;
constexpr uint32_t PadHeld = 0x324218, PadPressed = 0x324210, PadRepeat = 0x324228;
constexpr uint32_t WsState = 0x4, WsSub = 0x5, WsHeld = 0x8, WsPressed = 0xA, WsRepeat = 0xC,
    WsExtrasCount = 0x7574, WsExtras = 0x7578, WsCostumes = 0x787C;
constexpr uint8_t StateBack = 8, StateCharacter = 9, StateDone = 10;
constexpr uint16_t ButtonOk = 0x10, ButtonInfo = 0x200;
constexpr uint32_t ParamSlot = 0xC, ParamVariant = 0xD;

// Guest functions called here.
constexpr uint32_t SetupInit = 0x581740, SetupBuild = 0x581820, CharacterSelect = 0x584D90,
    SetupRelease = 0x582150;                                                   // overlay 2
constexpr uint32_t ClearRecords = 0x574DD0, ReleaseChannel0 = 0x576610, StartChannel0 = 0x5765C0,
    BuildView = 0x5D01F0;                                                      // overlay 4
constexpr uint32_t StopLobbyMovie = 0x37B2F0, PlaySelectMovie = 0x37AB00, MovieStatus = 0x37A9B0,
    StopMovie = 0x37A4E0, PlayLobbyMovie = 0x37B260;                           // overlay 1
constexpr uint32_t LoadStartBank = 0x1D3BA0, LoadFont = 0x1B4AB0, LoadLobbyBanks = 0x1D4C00,
    StartStream = 0x1BA170, Transition = 0x1BC1D0, ClearTransition = 0x1BC2B0, Sound = 0x1B8850;
constexpr uint32_t ReturnSentinel = 0x8;   // never code: ends a call made from here

bool enabled() {
    static const bool value = [] {
        const char* setting = std::getenv("REO_ONLINE_CHARACTER_SELECT");
        return !(setting && std::strcmp(setting, "0") == 0);
    }();
    return value;
}
bool verbose() {   // like the other overrides: test builds and OUTBREAK_DEBUG_LOGS
    static const bool value = [] {
        const char* trace = std::getenv("REO_NET_TRACE");
        const char* debug = std::getenv("OUTBREAK_DEBUG_LOGS");
        if (debug && *debug) return std::strcmp(debug, "0") != 0;
#ifdef OUTBREAK_TEST_BUILD
        (void)trace;
        return true;
#else
        return trace && *trace && std::strcmp(trace, "0") != 0;
#endif
    }();
    return value;
}

bool inRam(uint32_t address, uint32_t bytes) {
    return address >= 0x100000 && address < RamBytes && bytes <= RamBytes - address;
}
uint32_t get32(const uint8_t* rdram, uint32_t address) {
    uint32_t v; std::memcpy(&v, rdram + address, 4); return v;
}
uint16_t get16(const uint8_t* rdram, uint32_t address) {
    uint16_t v; std::memcpy(&v, rdram + address, 2); return v;
}
void set16(uint8_t* rdram, uint32_t address, uint16_t v) { std::memcpy(rdram + address, &v, 2); }
bool overlayLoaded(const uint8_t* rdram, uint32_t base, uint32_t id) {
    return get32(rdram, base) == OverlayMagic && get32(rdram, base + 4) == id;
}

// Runs a guest function to its return, as the dispatcher would, and gives back v0.
// Registers are restored afterwards; overlayId selects the 570000 slot for this thread.
struct OverlayScope {   // the override never outlives the call, even if it throws
    explicit OverlayScope(uint32_t id) : active(id != 0) { if (active) ps2SetThreadOverlayOverride(OverlayBase, id); }
    ~OverlayScope() { if (active) ps2SetThreadOverlayOverride(0, 0); }
    bool active;
};
// The caller's view of a call: its registers come back as a callee that saved them would
// leave them; VU0, COP0 and FPU control state stay as the callee left them.
struct SavedRegisters {
    explicit SavedRegisters(const R5900Context* ctx)
        : hi(ctx->hi), lo(ctx->lo), hi1(ctx->hi1), lo1(ctx->lo1), sa(ctx->sa), pc(ctx->pc),
          branch(ctx->branch_pc), delay(ctx->in_delay_slot) {
        std::memcpy(r, ctx->r, sizeof(r));
        std::memcpy(f, ctx->f, sizeof(f));
    }
    void restore(R5900Context* ctx) const {
        std::memcpy(ctx->r, r, sizeof(r));
        std::memcpy(ctx->f, f, sizeof(f));
        ctx->hi = hi; ctx->lo = lo; ctx->hi1 = hi1; ctx->lo1 = lo1; ctx->sa = sa;
        ctx->pc = pc; ctx->branch_pc = branch; ctx->in_delay_slot = delay;
    }
    __m128i r[32];
    float f[32];
    uint64_t hi, lo, hi1, lo1;
    uint32_t sa, pc, branch;
    bool delay;
};
uint32_t callGuest(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, uint32_t entry,
                   std::initializer_list<uint32_t> args = {}, uint32_t overlayId = 0) {
    const SavedRegisters saved(ctx);
    int reg = 4;   // a0-a3 (SET_GPR_U32 evaluates its register argument twice: no reg++ in it)
    for (uint32_t value : args) {
        if (reg <= 7) SET_GPR_U32(ctx, reg, value);
        ++reg;
    }
    SET_GPR_U32(ctx, 31, ReturnSentinel);
    ctx->pc = entry;
    {
        const OverlayScope scope(overlayId);
        const uint32_t workspace = get32(rdram, WorkspacePointer);
        if (overlayId == SelectOverlay) std::memcpy(rdram + WorkspacePointer, &SelectWorkspace, 4);
        unsigned steps = 0;
        while (ctx->pc != ReturnSentinel && ctx->pc != 0 && steps++ < 4000000)
            runtime->lookupFunction(ctx->pc)(rdram, ctx, runtime);
        if (overlayId == SelectOverlay) std::memcpy(rdram + WorkspacePointer, &workspace, 4);
    }
    const uint32_t result = GPR_U32(ctx, 2);
    saved.restore(ctx);
    return result;
}

// Graphics pools (256 records each). The selection registers 28 textures (select.tex and
// the save icon), each with an asset registry slot and, for indexed images, a palette.
// A full pool is not refused by the original code: 19D120 / 19D3F0 then return 257 and
// the record lands past the pool, over the residency list (29BED0), so check first.
constexpr uint32_t TexturePool = 0x298680, PalettePool = 0x294E80, PoolStride = 56, PoolActive = 0x34;
constexpr uint32_t AssetRegistry = 0x341640, AssetStride = 16;
constexpr unsigned SelectionTextures = 28;
struct PoolUse { unsigned textures = 0, palettes = 0, assets = 0; };
PoolUse freeSlots(const uint8_t* rdram) {
    PoolUse free;
    for (uint32_t i = 0; i < 256; ++i) {
        free.textures += rdram[TexturePool + i * PoolStride + PoolActive] == 0;
        free.palettes += rdram[PalettePool + i * PoolStride + PoolActive] == 0;
        free.assets += get32(rdram, AssetRegistry + i * AssetStride) == 0;
    }
    return free;
}
// What the selection is running, for the texture guard's log.
const char* selectionCall = nullptr;

// 1984D0(packed handle, ...) turns a texture (low 16 bits) and palette (high 16) into GS
// state. It does not bound the handles: one above 256 reads a "record" past the pool,
// and a garbage level count (+30) makes it fill one stack slot per level past its six,
// overwriting its saved return address (v40: pc 1 after a run of 19D040 calls). Such a
// handle is refused the way the original refuses a texture that is not resident (v0 0).
unsigned refusedHandles = 0;
void textureState(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t handle = GPR_U32(ctx, 4);
    const uint32_t texture = handle & 0xFFFF, palette = handle >> 16;
    const uint32_t record = TexturePool + (texture ? texture - 1 : 0) * PoolStride;
    const bool bad = texture > 256 || palette > 256 ||
                     (texture && rdram[record + PoolActive] && get32(rdram, record + 0x30) > 8);
    if (!bad) { sub_001984D0_0x1984d0(rdram, ctx, runtime); return; }
    if (refusedHandles++ < 16) {
        // Return addresses on the guest stack (words pointing into code), innermost first.
        char trail[200] = "";
        size_t at = 0;
        const uint32_t sp = GPR_U32(ctx, 29);
        for (uint32_t a = sp; a < sp + 0x600 && inRam(a, 4) && at < sizeof(trail) - 10; a += 4) {
            const uint32_t w = get32(rdram, a);
            if ((w & 3) == 0 && ((w >= 0x100000 && w < 0x36F100) || (w >= 0x370000 && w < 0x38CD80) ||
                                 (w >= 0x570000 && w < NetworkCodeEnd)))
                at += size_t(std::snprintf(trail + at, sizeof(trail) - at, " %x", w));
        }
        std::fprintf(stderr, "[CHAR-SELECT] texture state refused: handle %08x from %08x (record levels %u, size %dx%d, "
                     "psm %u) during %s; stack%s\n", handle, GPR_U32(ctx, 31),
                     texture <= 256 ? get32(rdram, record + 0x30) : 0u,
                     texture <= 256 ? int(int16_t(get16(rdram, record + 0x1A))) : 0,
                     texture <= 256 ? int(int16_t(get16(rdram, record + 0x1C))) : 0,
                     texture <= 256 ? get32(rdram, record + 0x20) : 0u, selectionCall ? selectionCall : "the game",
                     trail);
    }
    SET_GPR_U32(ctx, 2, 0);
    ctx->pc = GPR_U32(ctx, 31);
}

// Diagnostics: workspace sprite records (72 bytes from +134C) whose texture index (+30)
// is outside the selection's 27 textures, visible (+2) or not.
void auditRecords(const uint8_t* rdram, uint32_t ws, const char* when) {
    char line[400] = "";
    size_t at = 0;
    unsigned bad = 0, visibleBad = 0;
    for (uint32_t off = 0x134C; off + 72 <= WorkspaceBytes; off += 72) {
        const uint32_t index = get32(rdram, ws + off + 0x30);
        if (index < 28) continue;
        ++bad;
        const bool visible = get16(rdram, ws + off + 2) != 0;
        visibleBad += visible;
        if (at < sizeof(line) - 24)
            at += size_t(std::snprintf(line + at, sizeof(line) - at, " %x:%x%s", off, index, visible ? "v" : ""));
    }
    std::fprintf(stderr, "[CHAR-SELECT] records %s: workspace %08x, %u with a texture index >= 28 (%u visible):%s\n",
                 when, ws, bad, visibleBad, line);
}

// Which asset groups (key & FF00) hold the registry, for the log.
void logAssets(const uint8_t* rdram) {
    unsigned counts[256] = {};
    for (uint32_t i = 0; i < 256; ++i)
        if (get32(rdram, AssetRegistry + i * AssetStride))
            ++counts[(get32(rdram, AssetRegistry + i * AssetStride + 4) >> 8) & 0xFF];
    char line[600] = "";
    size_t used = 0;
    for (unsigned g = 0; g < 256 && used < sizeof(line) - 16; ++g)
        if (counts[g]) used += size_t(std::snprintf(line + used, sizeof(line) - used, " %02X00:%u", g, counts[g]));
    std::fprintf(stderr, "[CHAR-SELECT] asset keys in use (group:count):%s\n", line);
}

std::vector<uint8_t> selectImage;   // overlay 2 as loaded (guest thread only)
bool panelPatched = false;

// Room context helpers.
uint8_t room8(const uint8_t* rdram, uint32_t offset) { return rdram[Room + offset]; }
struct Choice { uint8_t kind = 0, costume = 0, id = 0; };
int findEntry(const uint8_t* rdram, const Choice& c) {
    const int count = int16_t(get16(rdram, Room + RoomCount));
    for (int i = 0; i < count && i < 160; ++i) {
        const uint32_t e = Room + RoomEntries + 4u * uint32_t(i);
        if (rdram[e] != c.kind || rdram[e + 2] != c.id) continue;
        if (c.kind == 0 && rdram[e + 1] != c.costume) continue;
        return i;
    }
    return -1;
}
// 5CE0C0: an NPC id (one-based) to its base character, 999 when unknown.
int baseCharacter(const uint8_t* rdram, int id) {
    for (uint32_t e = NpcTable, n = 0; n < 512; e += 12, ++n) {
        const uint16_t entry = get16(rdram, e);
        if (entry == 999) break;
        if (int(entry) == id - 1) return rdram[e + 2];
    }
    return 999;
}
// 5CDF10's test: is this choice the same character as a member's?
bool taken(const uint8_t* rdram, const Choice& c) {
    for (uint32_t m = 0; m < 4; ++m) {
        const uint32_t member = Room + RoomMembers + m * MemberStride;
        if (!rdram[member]) continue;
        const int kind = int16_t(get16(rdram, member + MemberPayload + 0xCA));
        const int id = int16_t(get16(rdram, member + MemberPayload + 0xC8));
        if (c.kind == 0) {
            if (kind != 0 ? baseCharacter(rdram, id) == c.id : id == c.id) return true;
        } else if (kind == 0) {
            if (baseCharacter(rdram, c.id) == id) return true;
        } else if (id == c.id || baseCharacter(rdram, c.id) == baseCharacter(rdram, id)) {
            return true;
        }
    }
    return false;
}

enum class Kind { None, Create, Enter };
struct Session {
    Kind kind = Kind::None;
    bool running = false;   // false while the selection movie starts
    int timer = 0, missed = 0;
    uint16_t lastStep = 0xFFFF;
    bool handled = false, audited = false;
    uint32_t workspace = 0;
    uint8_t view = 0;
    std::vector<uint8_t> code, setup;
} session;

// The selection's current highlight as a room entry (state 9 input substate).
bool highlighted(const uint8_t* rdram, Choice& out) {
    const uint32_t ws = session.workspace;
    const uint8_t slot = rdram[ParamAddress + ParamSlot], variant = rdram[ParamAddress + ParamVariant];
    if (slot == 8) {
        const uint32_t count = get32(rdram, ws + WsExtrasCount);
        if (variant >= count || count > 128) return false;
        const uint32_t bit = get32(rdram, ws + WsExtras + 4u * variant);
        if (bit >= 128) return false;
        out = {1, 0, uint8_t(get16(rdram, NpcTable + 12u * bit) + 1)};
        return true;
    }
    if (slot >= 8) return false;
    for (uint32_t j = 0, n = 0; j < 3; ++j) {
        if (!get32(rdram, ws + WsCostumes + 12u * slot + 4u * j)) continue;
        if (n++ == variant) { out = {0, uint8_t(j), slot}; return true; }
    }
    return false;
}
// What OK left in the setup block, as a room entry.
Choice confirmed(const uint8_t* rdram) {
    const uint16_t npc = get16(rdram, SetupNpc);
    if (npc) return {1, 0, uint8_t(npc)};
    return {0, rdram[SetupCostume], rdram[SetupCharacter]};
}

void restoreBytes(uint8_t* rdram, uint32_t address, const std::vector<uint8_t>& bytes) {
    if (!bytes.empty()) std::memcpy(rdram + address, bytes.data(), bytes.size());
}

bool start(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, Kind kind) {
    const uint32_t ws = SelectWorkspace, load = get32(rdram, LoadBufferPointer);
    const char* why = nullptr;
    if (selectImage.size() != ImageEnd - OverlayBase) why = "the single-player overlay was not seen";
    else if (!overlayLoaded(rdram, SubOverlayBase, SubOverlay)) why = "overlay 1 (movies) is not loaded";
    else if (!inRam(load, LoadBufferUsed)) why = "no load buffer";
    const PoolUse free = freeSlots(rdram);
    if (!why && (free.textures < SelectionTextures || free.palettes < SelectionTextures ||
                 free.assets < SelectionTextures))
        why = "too few free texture slots";
    std::fprintf(stderr, "[CHAR-SELECT] free slots: textures %u, palettes %u, assets %u (needs %u each)\n",
                 free.textures, free.palettes, free.assets, SelectionTextures);
    if (why) {
        logAssets(rdram);
        std::fprintf(stderr, "[CHAR-SELECT] not opened: %s; the room keeps its character\n", why);
        return false;
    }
    const auto begin = std::chrono::steady_clock::now();
    session = {};
    session.kind = kind;
    session.workspace = ws;
    session.view = room8(rdram, RoomView);
    session.code.assign(rdram + OverlayBase + ImageHeader, rdram + CopiedEnd);
    session.setup.assign(rdram + SetupBlock, rdram + SetupBlock + SetupBytes);
    std::vector<uint8_t> loadArea(rdram + load, rdram + load + LoadBufferUsed);

    std::memcpy(rdram + OverlayBase + ImageHeader, selectImage.data() + ImageHeader,
                ImageEnd - OverlayBase - ImageHeader);
    std::memset(rdram + ParamAddress, 0, 0x40);
    callGuest(rdram, ctx, runtime, ClearRecords);
    callGuest(rdram, ctx, runtime, StopLobbyMovie);
    callGuest(rdram, ctx, runtime, ReleaseChannel0);
    callGuest(rdram, ctx, runtime, LoadStartBank);
    callGuest(rdram, ctx, runtime, LoadFont, {6});
    selectionCall = "loading its textures (581740)";
    callGuest(rdram, ctx, runtime, SetupInit, {}, SelectOverlay);
    std::memcpy(rdram + load, loadArea.data(), loadArea.size());   // textures are in the heap now
    if (verbose()) {
        const PoolUse after = freeSlots(rdram);
        char handles[400] = "";
        size_t at = 0;
        for (uint32_t i = 0; i < 27 && at < sizeof(handles) - 12; ++i)
            at += size_t(std::snprintf(handles + at, sizeof(handles) - at, " %x", get32(rdram, ws + 0x8F4 + 4 * i)));
        std::fprintf(stderr, "[CHAR-SELECT] selection textures loaded: free textures %u, palettes %u, assets %u; "
                     "handles%s, icon %x\n", after.textures, after.palettes, after.assets, handles,
                     get32(rdram, ws + 0x856C));
    }
    rdram[SetupScenario] = uint8_t(get16(rdram, Room + RoomScenario));
    selectionCall = "building its records (581820)";
    callGuest(rdram, ctx, runtime, SetupBuild, {ParamAddress}, SelectOverlay);
    selectionCall = nullptr;
    rdram[ws + WsState] = StateCharacter;
    rdram[ws + WsSub] = 0;
    rdram[ws + 6] = 0;
    callGuest(rdram, ctx, runtime, PlaySelectMovie, {0xE});
    session.timer = 150;   // as 582230 state 7: up to 150 updates for the movie
    if (verbose()) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::fprintf(stderr, "[CHAR-SELECT] opened for %s (entry %d of %d) in %.1f ms; workspace %08x, load buffer "
                     "%08x, image name %.8s, layout 58FB30 %02x %02x\n",
                     kind == Kind::Create ? "a new room" : "entering a room",
                     int(int16_t(get16(rdram, Room + RoomChoice))), int(int16_t(get16(rdram, Room + RoomCount))), ms,
                     ws, load, reinterpret_cast<const char*>(selectImage.data() + 0x20), rdram[0x58FB30], rdram[0x58FB31]);
    }
    return true;
}

// Leaves the selection: everything it changed comes back. rebuild = the room screen is
// still the current one (otherwise the network flow moved on, e.g. an error notice).
void finish(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, bool rebuild) {
    callGuest(rdram, ctx, runtime, SetupRelease, {ParamAddress}, SelectOverlay);
    callGuest(rdram, ctx, runtime, StopMovie);
    restoreBytes(rdram, OverlayBase + ImageHeader, session.code);
    restoreBytes(rdram, SetupBlock, session.setup);
    callGuest(rdram, ctx, runtime, ClearTransition);
    callGuest(rdram, ctx, runtime, LoadFont, {7});
    callGuest(rdram, ctx, runtime, LoadLobbyBanks);
    callGuest(rdram, ctx, runtime, PlayLobbyMovie);
    callGuest(rdram, ctx, runtime, ReleaseChannel0);
    callGuest(rdram, ctx, runtime, StartChannel0, {0x3D});
    if (rebuild)
        callGuest(rdram, ctx, runtime, BuildView, {session.kind == Kind::Create ? 2u : uint32_t(int8_t(session.view))});
    session.kind = Kind::None;
    session.code.clear();
    session.setup.clear();
}

// Stats panel, over the lower right of the large portrait. Values from the obsrv.org
// wiki's Character Statistics (wiki.obsrv.org, Main.CharacterStatistics): Vitality (NPCs
// get a random value in the range), Infection = 100 / virus rate per minute (the same
// minutes as the Fandom guide's "time to completion"), Speed (m/s), Attack (power), HP
// (starting condition), Items (starting item). Keyed by the game's own names (tables
// 235450 / 235D20); the wiki's internal names in brackets map the generic NPCs.
// MASKMAN is the wiki's Axeman (listed with Mark; the portrait follows the game's type).
struct Stats { const char *name, *vitality, *infection, *speed, *attack, *hp, *items; };
constexpr Stats CharacterStats[] = {
    {"KEVIN", "2300", "84 min", "3.01", "100%", "FINE", ".45 Auto Mag"},
    {"AL:B", "1300-1600", "93 min", "2.96", "114%", "FINE", "Mixed Herb (G+G+G)"},
    {"BILLY", "2000-2500", "70 min", "3.01", "82%", "FINE", "Recovery Pill (1)"},
    {"BONE", "1300-1600", "70 min", "2.98", "100%", "FINE", "Mixed Herb (G+R+B)"},
    {"CONRAD", "1300-1600", "84 min", "2.96", "100%", "FINE", "Antidote (1)"},
    {"DANNY", "2600-3000", "120 min", "2.69", "112%", "FINE", "Iron Pipe"},
    {"DANNY:B", "3100-3500", "84 min", "2.09", "116%", "FINE", "First Aid Spray"},
    {"UBCS2", "2600-3000", "84 min", "2.69", "121%", "FINE", "Handgun Rounds (15)"},   // Dustin
    {"HUNK", "3100-3500", "70 min", "2.69", "130%", "FINE", "First Aid Spray"},
    {"HUNK:B", "2000-2500", "70 min", "2.98", "130%", "FINE", "Handgun Rounds (30)"},
    {"UBCS1", "3100-3500", "93 min", "2.98", "118%", "FINE", "First Aid Spray"},   // Karl
    {"U.S.S.1", "2600-3000", "70 min", "2.87", "110%", "FINE", "First Aid Spray"},   // Luke
    {"MIGUEL", "2000-2500", "84 min", "2.98", "105%", "FINE", "Handgun Rounds (20)"},
    {"Mr.RED", "500-800", "53 min", "1.72", "150%", "DANGER", "None"},
    {"RAYMOND", "2000-2500", "84 min", "2.96", "102%", "FINE", "Handgun Rounds (30)"},
    {"MAN5", "1300-1600", "84 min", "2.98", "94%", "FINE", "Red Herb"},   // Rodney
    {"MARK", "3000", "76 min", "2.62", "100%", "FINE", "Handgun Magazine"},
    {"AARON", "3100-3500", "76 min", "2.33", "121%", "FINE", "Handgun Rounds (15)"},
    {"ARNOLD", "3100-3500", "76 min", "1.77", "122%", "FINE", "Iron Pipe"},
    {"AUSTIN", "2000-2500", "76 min", "2.45", "88%", "FINE", "Iron Pipe"},
    {"BOB", "3100-3500", "63 min", "2.14", "98%", "DANGER", "Handgun Rounds (10)"},
    {"CLINT", "2600-3000", "85 min", "2.72", "110%", "FINE", "First Aid Spray"},
    {"MAN4", "2000-2500", "85 min", "2.38", "87%", "FINE", "Handgun Rounds (10)"},   // Don
    {"ELLIOTT", "2600-3000", "76 min", "2.27", "119%", "FINE", "Iron Pipe"},
    {"GILL", "1300-1600", "54 min", "2.52", "96%", "FINE", "Mixed Herb (G+B)"},
    {"GILL:B", "2000-2500", "63 min", "2.78", "97%", "FINE", "Mixed Herb (G+R)"},
    {"MARVIN", "2000-2500", "63 min", "2.78", "100%", "FINE", "Hemostat (1)"},
    {"Mr.GOLD", "3600-4000", "152 min", "2.62", "150%", "FINE", "None"},
    {"MASKMAN", "3100-3500", "63 min", "2.45", "138%", "FINE", "Iron Pipe"},   // Axeman (the game's type is used)
    {"TONNY", "2600-3000", "63 min", "2.23", "91%", "DANGER", "Iron Pipe"},   // Tony
    {"JIM", "1800", "70 min", "2.58", "100%", "FINE", "Lucky Coin"},
    {"ANDY", "2000-2500", "70 min", "2.65", "83%", "DANGER", "Iron Pipe"},
    {"MAN7", "1300-1600", "78 min", "2.81", "100%", "FINE", "Mixed Herb (G+R)"},   // Chuck
    {"U.S.S.2", "2000-2500", "58 min", "2.55", "109%", "DANGER", "Iron Pipe"},   // Derek
    {"JEAN", "2600-3000", "78 min", "2.39", "92%", "FINE", "Blue Herb"},
    {"KURT:B", "2000-2500", "58 min", "2.63", "97%", "DANGER", "Hemostat (1)"},
    {"MAN8", "2000-2500", "70 min", "2.63", "100%", "FINE", "Iron Pipe"},   // Matthew
    {"MICKY", "1300-1600", "70 min", "2.18", "93%", "FINE", "Hemostat (1)"},   // Mickey
    {"Mr.GREEN", "3600-4000", "44 min", "2.81", "100%", "FINE", "None"},
    {"PETER", "2000-2500", "100 min", "2.41", "118%", "FINE", "Anti-Virus (1)"},
    {"SAMUEL", "2600-3000", "70 min", "2.89", "118%", "FINE", "Iron Pipe"},
    {"WILL", "1300-1600", "58 min", "2.89", "97%", "FINE", "Recovery Pill (1)"},
    {"GEORGE", "2100", "96 min", "2.57", "100%", "FINE", "Capsule Shooter"},
    {"AL", "2000-2500", "96 min", "2.60", "87%", "FINE", "Recovery Pill (1)"},
    {"AL:C", "2000-2500", "96 min", "2.60", "100%", "FINE", "Mixed Herb (G+G+G)"},
    {"ARTHUR", "1300-1600", "106 min", "2.88", "100%", "FINE", "Green Herb"},
    {"CARTER", "2000-2500", "106 min", "2.43", "92%", "FINE", "Anti-Virus (1)"},
    {"DORIAN", "2000-2500", "106 min", "2.65", "105%", "FINE", "Red Herb"},
    {"DOCTOR1", "1300-1600", "106 min", "2.38", "88%", "FINE", "First Aid Spray"},   // Ethan
    {"FRANK", "2600-3000", "80 min", "2.86", "91%", "DANGER", "Anti-Virus (3)"},
    {"FRED", "1300-1600", "96 min", "2.65", "100%", "FINE", "Mixed Herb (G+B)"},
    {"SCHOLAR1", "2600-3000", "106 min", "1.76", "96%", "FINE", "Blue Herb"},   // Frost
    {"SCHOLAR2", "2000-2500", "96 min", "2.52", "100%", "FINE", "Mixed Herb (G+R)"},   // Frost:B
    {"GARY", "2000-2500", "137 min", "2.34", "99%", "FINE", "First Aid Spray"},
    {"GARY:B", "2000-2500", "106 min", "2.34", "100%", "DANGER", "Iron Pipe"},
    {"GREG", "3600-4000", "106 min", "2.65", "85%", "FINE", "Anti-Virus (3)"},
    {"HARRY", "1300-1600", "96 min", "1.82", "84%", "FINE", "Mixed Herb (G+B)"},
    {"HURSH", "2000-2500", "80 min", "2.67", "90%", "DANGER", "Hemostat (1)"},   // Harsh
    {"DOCTOR2", "2000-2500", "80 min", "2.62", "100%", "FINE", "Antidote (1)"},   // Howard
    {"DOCTOR3", "2600-3000", "137 min", "2.94", "113%", "FINE", "Hemostat (1)"},   // Isaac
    {"JAKE", "900-1200", "106 min", "2.65", "87%", "FINE", "Mixed Herb (G+R+B)"},
    {"DOCTOR4", "2600-3000", "96 min", "2.67", "92%", "FINE", "Recovery Pill (3)"},   // Keith
    {"KURT", "2000-2500", "80 min", "2.60", "100%", "FINE", "Iron Pipe"},
    {"FIREMAN", "2600-3000", "137 min", "2.36", "111%", "FINE", "Recovery Pill (3)"},   // Len
    {"MAC", "2000-2500", "96 min", "2.88", "110%", "FINE", "Hemostat (1)"},   // MacDowell
    {"MATT", "1300-1600", "96 min", "2.57", "97%", "FINE", "Red Herb"},
    {"Mr.BLUE", "500-800", "192 min", "2.77", "80%", "FINE", "None"},
    {"MAN1", "2000-2500", "106 min", "2.86", "96%", "FINE", "Mixed Herb (G+R)"},   // Nicolas
    {"KEEPER1", "2000-2500", "96 min", "2.91", "100%", "FINE", "Mixed Herb (G+R)"},   // Patrick
    {"MAN9", "2600-3000", "96 min", "2.62", "100%", "FINE", "Mixed Herb (G+R)"},   // Richard
    {"MAN2", "3100-3500", "80 min", "1.82", "112%", "FINE", "Iron Pipe"},   // Sean
    {"DAVID", "2200", "96 min", "2.86", "100%", "FINE", "Lighter"},
    {"BEN", "2000-2500", "96 min", "2.81", "107%", "FINE", "Green Herb"},
    {"ERIC", "1300-1600", "106 min", "2.81", "115%", "FINE", "Handgun Rounds (20)"},
    {"KEEPER2", "2000-2500", "96 min", "2.84", "95%", "FINE", "Mixed Herb (G+B)"},   // Lloyd
    {"Mr.BLACK", "3600-4000", "192 min", "1.62", "132%", "DANGER", "None"},
    {"NATHAN", "2000-2500", "106 min", "2.84", "112%", "FINE", "Mixed Herb (G+G+G)"},
    {"MAN3", "2600-3000", "96 min", "2.70", "97%", "FINE", "Recovery Pill (1)"},   // Philip
    {"MAN6", "2600-3000", "96 min", "2.78", "109%", "FINE", "Mixed Herb (G+B)"},   // Robert
    {"RODRIGEZ", "2600-3000", "137 min", "2.43", "118%", "FINE", "Green Herb"},   // Rodriguez
    {"ROGER", "2000-2500", "96 min", "2.84", "100%", "FINE", "Mixed Herb (G+G)"},
    {"ALYSSA", "2000", "112 min", "2.90", "100%", "FINE", "Stun Gun"},
    {"NURSE2", "2600-3000", "70 min", "2.87", "84%", "FINE", "Recovery Pill (1)"},   // Elena
    {"KATE", "2000-2500", "112 min", "2.90", "89%", "FINE", "Mixed Herb (G+G)"},
    {"WOMAN2", "1300-1600", "125 min", "2.84", "100%", "FINE", "First Aid Spray"},   // Laura
    {"MONICA", "1300-1600", "125 min", "2.84", "98%", "FINE", "Mixed Herb (G+R+B)"},
    {"REGAN", "2000-2500", "125 min", "2.84", "100%", "FINE", "Antidote (1)"},
    {"RITA", "2600-3000", "125 min", "2.87", "113%", "FINE", "Handgun Rounds (15)"},
    {"YOKO", "1300", "128 min", "2.31", "100%", "FINE", "Charm"},
    {"YOKO:D", "2600-3000", "80 min", "2.08", "94%", "FINE", "Anti-Virus (3)"},   // Yoko:Z
    {"WOMAN3", "2000-2500", "80 min", "2.43", "100%", "FINE", "Red Herb"},   // Amelia
    {"REGAN:B", "2000-2500", "80 min", "2.43", "82%", "DANGER", "Hemostat (1)"},
    {"CINDY", "1500", "112 min", "2.68", "100%", "FINE", "Bandage"},
    {"DOROTHY", "3100-3500", "93 min", "2.65", "83%", "FINE", "Blue Herb"},
    {"WOMAN1", "2600-3000", "93 min", "2.46", "113%", "FINE", "Mixed Herb (G+G)"},   // Ginger
    {"NURSE1", "1300-1600", "125 min", "2.65", "97%", "FINE", "Mixed Herb (G+R+B)"},   // Kathy
    {"RINDA", "1300-1600", "112 min", "2.70", "96%", "FINE", "Recovery Pill (3)"},   // Linda
    {"MARY", "2000-2500", "159 min", "2.41", "97%", "FINE", "Recovery Pill (1)"},
};
constexpr uint32_t MainNames = 0x235450, NpcNames = 0x235D20, NpcCount = 90;
constexpr uint32_t PortraitRecord = 0x3284, PortraitBase = 0x58FC98, CarouselRecords = 0x2D74;
constexpr uint32_t TextOrder = 0x1B5610, TextPalette = 0x1B5640, TextSize = 0x1B55D0, TextColor = 0x1B5650,
    TextCursor = 0x1B55F0, TextDraw = 0x1B56A0;
// The stats panel's box and strings: in the selection overlay's own code bytes (inside
// 587640-587D50, never read by the recompiled code), so that single player can use them too.
constexpr uint32_t BoxRecord = 0x587800, BoxHandle = 0x587850, PanelText = 0x587860, PanelTextEnd = 0x587A00;

// The highlighted entry's game name and base character (0-7), from the selection's state
// (workspace ws, parameter block param).
bool highlightedCharacter(const uint8_t* rdram, uint32_t ws, uint32_t param, std::string& name, uint32_t& base) {
    const uint8_t slot = rdram[param + ParamSlot], variant = rdram[param + ParamVariant];
    uint32_t table = 0;
    if (slot < 8) {
        base = slot;
        table = MainNames + 4 * slot;
    } else if (slot == 8) {
        const uint32_t count = get32(rdram, ws + WsExtrasCount);
        if (variant >= count || count > 128) return false;
        const uint32_t bit = get32(rdram, ws + WsExtras + 4u * variant);
        if (bit >= NpcCount) return false;
        base = rdram[NpcTable + 12 * bit + 2];
        table = NpcNames + 4 * bit;
    } else {
        return false;
    }
    const uint32_t text = get32(rdram, table);
    if (!inRam(text, 16)) return false;
    name.clear();
    for (uint32_t i = 0; i < 15 && rdram[text + i]; ++i) name.push_back(char(rdram[text + i]));
    return base < 8;
}

// The selection update running now (584D90): online, or single player (its own blocks).
uint32_t drawingWorkspace = 0, drawingParam = 0;

// 584D90's draw (5857E0) hides the large portrait (record 18, texture base + character)
// on the NPC slot; while a selection runs, the NPC's base character's portrait is shown
// instead, set just before the sprite batch that holds it is drawn (587D50).
void selectionSprites(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t ws = drawingWorkspace, records = GPR_U32(ctx, 5), count = GPR_U32(ctx, 6);
    std::string name;
    uint32_t base = 0;
    if (ws && inRam(drawingParam, 0x10) && rdram[drawingParam + ParamSlot] == 8 &&
        ((records == ws + CarouselRecords && count == 0x36) || (records == ws + PortraitRecord && count == 1)) &&
        highlightedCharacter(rdram, ws, drawingParam, name, base)) {
        const uint32_t portrait = ws + PortraitRecord;
        const uint32_t texture = rdram[PortraitBase] + base;
        std::memcpy(rdram + portrait + 0x30, &texture, 4);
        set16(rdram, portrait + 2, 1);
    }
    o1_00587D50_0x587d50(rdram, ctx, runtime);
}

void drawStats(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, uint32_t ws, uint32_t param) {
    const uint8_t sub = rdram[ws + WsSub];
    if (rdram[ws + WsState] != StateCharacter || sub == 0 || sub > 5 || get32(rdram, ws + 0x24) == 1) return;
    std::string name;
    uint32_t base = 0;
    if (!highlightedCharacter(rdram, ws, param, name, base)) return;
    static constexpr Stats Unknown = {"", "?", "?", "?", "?", "?", "?"};
    const Stats* stats = &Unknown;
    for (const Stats& s : CharacterStats)
        if (name == s.name) { stats = &s; break; }
    // Dark translucent box behind the text (a solid sprite: 587D50 with a null texture,
    // mode 0 = alpha blend), so the text needs no outline: the font's per-frame glyph
    // budget (0x200, shared with the whole screen) ran out with five passes per string.
    std::memset(rdram + BoxRecord, 0, 0x48);
    std::memset(rdram + BoxHandle, 0, 4);
    set16(rdram, BoxRecord + 0, 1);
    set16(rdram, BoxRecord + 2, 1);
    set16(rdram, BoxRecord + 0x3C, 392);
    set16(rdram, BoxRecord + 0x3E, 292);
    set16(rdram, BoxRecord + 0x40, 244);
    set16(rdram, BoxRecord + 0x42, 100);
    const uint32_t boxColour = 0x58000000u;
    std::memcpy(rdram + BoxRecord + 0x44, &boxColour, 4);
    callGuest(rdram, ctx, runtime, 0x587D50u, {BoxHandle - 0x8F4, BoxRecord, 1}, SelectOverlay);
    const char* lines[6][2] = {{"Vitality", stats->vitality}, {"Infection", stats->infection},
                               {"Speed", stats->speed}, {"Attack", stats->attack},
                               {"HP", stats->hp}, {"Items", stats->items}};
    // Guest copies of the strings.
    uint32_t addresses[6][2];
    uint32_t at = PanelText;
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 2; ++j) {
            const size_t length = std::strlen(lines[i][j]) + 1;
            if (at + length > PanelTextEnd) return;
            std::memcpy(rdram + at, lines[i][j], length);
            addresses[i][j] = at;
            at += uint32_t((length + 3) & ~size_t(3));
        }
    constexpr int32_t Size = 14, Step = 16, LabelX = 398, ValueX = 467, Top = 296;
    constexpr uint32_t LabelColour = 0x80F0A060u, ValueColour = 0x80808080u;
    callGuest(rdram, ctx, runtime, TextOrder, {uint32_t(-2)});
    callGuest(rdram, ctx, runtime, TextPalette, {0});
    callGuest(rdram, ctx, runtime, TextSize, {uint32_t(Size)});
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 2; ++j) {
            const int32_t x = j ? ValueX : LabelX, y = Top + i * Step;
            callGuest(rdram, ctx, runtime, TextColor, {j ? ValueColour : LabelColour});
            callGuest(rdram, ctx, runtime, TextCursor, {uint32_t(x), uint32_t(y)});
            callGuest(rdram, ctx, runtime, TextDraw, {addresses[i][j]});
        }
}

// One update of an open selection, in place of the room screen's input handler.
void update(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    session.handled = true;
    session.missed = 0;
    const uint32_t ws = session.workspace;
    if (!session.running) {
        if (callGuest(rdram, ctx, runtime, MovieStatus) == 2 || --session.timer <= 0) {
            callGuest(rdram, ctx, runtime, StartStream, {0, 0x45, 0});   // selection music
            callGuest(rdram, ctx, runtime, Transition, {8});
            session.running = true;
            if (verbose()) std::fprintf(stderr, "[CHAR-SELECT] movie ready (%d updates left)\n", session.timer);
        }
        return;
    }
    const uint16_t step = uint16_t(rdram[ws + WsState] << 8 | rdram[ws + WsSub]);
    if (verbose() && step != session.lastStep) {
        const PoolUse free = freeSlots(rdram);
        std::fprintf(stderr, "[CHAR-SELECT] state %u.%u (free textures %u, palettes %u, assets %u)\n",
                     step >> 8, step & 0xFF, free.textures, free.palettes, free.assets);
        session.lastStep = step;
    }
    set16(rdram, ws + WsHeld, uint16_t(get32(rdram, PadHeld)));
    uint16_t pressed = uint16_t(get32(rdram, PadPressed));
    pressed &= uint16_t(~ButtonInfo);   // goal details need the single-player event list
    Choice choice;
    if (session.kind == Kind::Enter && rdram[ws + WsSub] == 1 && (pressed & ButtonOk) && highlighted(rdram, choice) &&
        taken(rdram, choice)) {
        pressed &= uint16_t(~ButtonOk);
        callGuest(rdram, ctx, runtime, Sound, {1});
        if (verbose()) std::fprintf(stderr, "[CHAR-SELECT] refused: a member already plays that character\n");
    }
    set16(rdram, ws + WsPressed, pressed);
    set16(rdram, ws + WsRepeat, uint16_t(get16(rdram, PadRepeat) | pressed));
    const bool firstUpdate = verbose() && !session.audited;
    if (firstUpdate) auditRecords(rdram, ws, "before the first update");
    selectionCall = "a selection update (584D90)";
    drawingWorkspace = session.running ? ws : 0;
    drawingParam = ParamAddress;
    callGuest(rdram, ctx, runtime, CharacterSelect, {ParamAddress, ws}, SelectOverlay);
    drawingWorkspace = drawingParam = 0;
    selectionCall = nullptr;
    if (firstUpdate) {
        auditRecords(rdram, ws, "after the first update");
        session.audited = true;
    }
    drawStats(rdram, ctx, runtime, ws, ParamAddress);

    const uint8_t state = rdram[ws + WsState];
    if (state != StateDone && state != StateBack) return;
    const Kind kind = session.kind;
    const Choice picked = confirmed(rdram);
    const int entry = state == StateDone ? findEntry(rdram, picked) : -1;
    finish(rdram, ctx, runtime, true);
    if (verbose())
        std::fprintf(stderr, "[CHAR-SELECT] %s: kind %u costume %u id %u -> entry %d\n",
                     state == StateDone ? "OK" : "back", picked.kind, picked.costume, picked.id, entry);
    if (entry < 0) return;   // back (or an entry the room list lacks): stay on the room screen
    set16(rdram, Room + RoomChoice, uint16_t(entry));
    if (kind == Kind::Create) {   // what the Finish button does (5CCDB0)
        rdram[Room + RoomStep] = 3;
        rdram[Room + RoomSub] = 0;
    } else {                      // what Enter Room does (5CDCE0)
        rdram[Room + RoomStep] = 2;
        rdram[Room + RoomSub] = 0;
        rdram[Room + RoomView] = 0;
    }
}

bool featureReady() { return enabled() && panelPatched; }

void returnToCaller(R5900Context* ctx) { ctx->pc = GPR_U32(ctx, 31); }

// RULE screen fields (step 2).
void ruleFields(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind == Kind::Create) { update(rdram, ctx, runtime); returnToCaller(ctx); return; }
    const uint8_t step = room8(rdram, RoomStep), sub = room8(rdram, RoomSub), field = room8(rdram, RoomField);
    o3_005CCDB0_0x5ccdb0(rdram, ctx, runtime);
    if (!featureReady() || step != 2 || sub != 1 || field != FieldFinish || room8(rdram, RoomStep) != 3) return;
    const R5900Context after = *ctx;
    if (start(rdram, ctx, runtime, Kind::Create)) {
        rdram[Room + RoomStep] = 2;
        rdram[Room + RoomSub] = 1;
    }
    *ctx = after;
}
// RULE field navigation: the character row is not there.
void ruleNextField(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint8_t previous = uint8_t(GPR_U32(ctx, 5));
    o3_005CD420_0x5cd420(rdram, ctx, runtime);
    if (!featureReady() || uint8_t(GPR_U32(ctx, 2)) != FieldCharacter) return;
    SET_GPR_U32(ctx, 2, previous < FieldCharacter ? FieldFinish : FieldCharacter - 1);
}
// Enter room (step 1): only the Enter Room field.
void enterRoom(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind == Kind::Enter) { update(rdram, ctx, runtime); returnToCaller(ctx); return; }
    if (!featureReady()) { o3_005CDCE0_0x5cdce0(rdram, ctx, runtime); return; }
    const uint8_t step = room8(rdram, RoomStep), sub = room8(rdram, RoomSub), view = room8(rdram, RoomView);
    if (sub == 1) rdram[Room + RoomEnterField] = 1;
    o3_005CDCE0_0x5cdce0(rdram, ctx, runtime);
    rdram[Room + RoomEnterField] = 1;
    if (step != 1 || sub != 1 || room8(rdram, RoomStep) != 2) return;
    const R5900Context after = *ctx;
    rdram[Room + RoomView] = view;
    if (start(rdram, ctx, runtime, Kind::Enter)) {
        rdram[Room + RoomStep] = 1;
        rdram[Room + RoomSub] = 1;
    } else {
        rdram[Room + RoomView] = 0;
    }
    *ctx = after;
}

bool drawingRoom = false;   // inside the room views' text callback
void ruleText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    drawingRoom = featureReady();
    o3_005D0610_0x5d0610(rdram, ctx, runtime);
    drawingRoom = false;
}
void enterText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    drawingRoom = featureReady();
    o3_005D1330_0x5d1330(rdram, ctx, runtime);
    drawingRoom = false;
}
void drawText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (drawingRoom) {
        const uint32_t x = GPR_U32(ctx, 4), y = GPR_U32(ctx, 5), text = GPR_U32(ctx, 7);
        if (y == RowY && (text == CharacterLabel || x == CharacterNameX)) { returnToCaller(ctx); return; }
        if (y == ButtonY && (x == FinishX || x == EnterX)) {
            std::memcpy(rdram + LabelAddress, Label, sizeof(Label));
            SET_GPR_U32(ctx, 4, uint32_t(LabelX));
            SET_GPR_U32(ctx, 7, LabelAddress);
        }
    }
    o3_005F60B0_0x5f60b0(rdram, ctx, runtime);
}
void fieldFrame(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t record = GPR_U32(ctx, 4);
    o3_005D0D30_0x5d0d30(rdram, ctx, runtime);
    if (featureReady() && inRam(record, 4) && rdram[record + 2] == 1) rdram[record + 1] = 0;   // character icon
}
// Network front end, once per update: a selection whose room screen stopped running
// (the flow moved on, e.g. a lost connection) is closed.
void frontEnd(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    session.handled = false;
    o3_005F3A40_0x5f3a40(rdram, ctx, runtime);
    if (session.kind == Kind::None || session.handled || ++session.missed < 30) return;
    const R5900Context after = *ctx;
    std::fprintf(stderr, "[CHAR-SELECT] closed: the room screen is gone\n");
    finish(rdram, ctx, runtime, false);
    *ctx = after;
}

// Single player: the selection's update 584D90(param, workspace) gets the NPC's portrait
// and the stats panel too. An online selection does both around its own call.
void singlePlayerSelect(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind != Kind::None) { o1_00584D90_0x584d90(rdram, ctx, runtime); return; }
    const uint32_t param = GPR_U32(ctx, 4), ws = GPR_U32(ctx, 5);
    const bool valid = inRam(ws, WorkspaceBytes) && inRam(param, 0x10);
    drawingWorkspace = valid ? ws : 0;
    drawingParam = param;
    o1_00584D90_0x584d90(rdram, ctx, runtime);
    drawingWorkspace = drawingParam = 0;
    if (valid) drawStats(rdram, ctx, runtime, ws, param);
}

// Overlay loader 1A95A0(dat index): keep the single-player overlay's image, and mark
// the network overlay's room panel (piece 11 ends the chain) when it is loaded.
void loadOverlay(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t before = get32(rdram, OverlayBase + 4);
    sub_001A95A0_0x1a95a0(rdram, ctx, runtime);
    // The kept image has the texts and sprites of the chosen game language too.
    reo::overlay_strings::patch(rdram);
    if (!enabled() || get32(rdram, OverlayBase) != OverlayMagic) return;
    const uint32_t loaded = get32(rdram, OverlayBase + 4);
    if (loaded == before) return;
    if (loaded == SelectOverlay) {
        selectImage.assign(rdram + OverlayBase, rdram + ImageEnd);
    } else if (loaded == NetworkOverlay) {
        panelPatched = false;
        if (selectImage.size() == ImageEnd - OverlayBase &&
            std::memcmp(rdram + PanelPieceAddress, PanelPiece, sizeof(PanelPiece)) == 0) {
            rdram[PanelPieceAddress] = 0;
            panelPatched = true;
        }
        std::fprintf(stderr, panelPatched ? "[CHAR-SELECT] room screens: Character Select opens the full selection\n"
                                          : "[CHAR-SELECT] room screens unchanged (no single-player overlay image or unknown panel)\n");
    }
}
} // namespace

void install(PS2Runtime& runtime) {
    if (!enabled()) {
        std::fprintf(stderr, "[CHAR-SELECT] disabled by REO_ONLINE_CHARACTER_SELECT=0\n");
        return;
    }
    static_assert(NetworkCodeEnd > Scratch + 0x80 && SelectWorkspace >= ImageEnd && CopiedEnd <= Scratch,
                  "image, workspace and scratch inside the network code bytes, apart");
    static_assert(BoxRecord >= 0x587640 && PanelTextEnd <= 0x587D50, "panel scratch inside 587640's code bytes");
    runtime.registerFunction(0x1A95A0u, loadOverlay);
    runtime.registerFunction(0x1984D0u, textureState);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, SelectOverlay, 0x587D50u, selectionSprites);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, SelectOverlay, 0x584D90u, singlePlayerSelect);
    auto room =[&runtime](uint32_t address, PS2Runtime::RecompiledFunction fn) {
        runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, NetworkOverlay, address, fn);
    };
    room(0x5CCDB0u, ruleFields);
    room(0x5CD420u, ruleNextField);
    room(0x5CDCE0u, enterRoom);
    room(0x5D0610u, ruleText);
    room(0x5D1330u, enterText);
    room(0x5F60B0u, drawText);
    room(0x5D0D30u, fieldFrame);
    room(0x5F3A40u, frontEnd);
}
} // namespace reo_online_character_select
