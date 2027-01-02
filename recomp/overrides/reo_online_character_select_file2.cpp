// SPDX-License-Identifier: GPL-3.0-only
// Full character select for online rooms, File #2 (REO_ONLINE_CHARACTER_SELECT=0 disables).
// The File #1 version is reo_online_character_select.cpp; this one follows it.
//
// Creating a room (RULE screen) and entering one pick the character on a single row, one
// entry per left/right press (the 8 characters with their unlocked costumes and the
// unlocked NPCs). Here that row is gone and the confirm button reads "Character Select":
// it opens the single-player character select (portraits, costumes with up/down, and the
// extra slot leading to the NPC screen, one row per character type), and OK there continues
// the original flow (create the room / enter it) with that character. Rooms take any
// unlocked NPC in every scenario (originally only those the scenario's mask allowed).
//
// Network overlay (BIN/3.DAT, runtime id 4, base 58D000), room context 6E2ED0 (laid out as
// in File #1): +4 chosen entry (half), +6 scenario, +A entry count, +E frontend phase, +F
// step, +10 substep, +11 view, +1A + 4 * i entries {kind (0 character, 1 NPC), costume, id}
// built by 5EBFA0 (characters and NPCs the scenario allows: 597E60 / 597EB0 masks, NPC id
// one-based), +908 RULE field (0 title, 1 password, 2-7 rules, 8 scenario, 9 character,
// A finish), +909 enter-room field (0 character, 1 Enter Room).
//   - RULE fields 5E70A0 (step 2): confirm on A moves to step 3. Navigation 5E7700(new,
//     old) now skips field 9.
//   - Enter room 5E7FF0 (step 1): confirm on field 1 moves to step 2. 5E83D0(room, entry)
//     says whether a member already plays that entry.
//   - Both views (5EA580 modes 0-2, drawn by 5EA9A0 / 5EB6C0) draw the panel sprite chain
//     at 634CA0 (20-byte pieces, byte 0 = more pieces follow; the same chain as File #1):
//     pieces 12-15 are the character row's box; piece 11 now ends the chain. Text (60B260)
//     at y 152 (label and name) is not drawn; the button text at y 16E is replaced. The
//     character icon (5EB0C0, record type 1) is hidden.
// Single-player character select (BIN/1.DAT, runtime id 2, same base). 59BC60(param) loads
// the item texts (spitem2.dat, 157F60) at *(3009BC), puts its workspace (AD00 bytes) right
// after them, keeps it in 5B7D30 and registers textures 4200-4222 (select.tex, loaded and
// unpacked in the load buffer *(30099C), copied to the texture heap). 59BDA0(param) builds
// the records and lists. States (workspace +8, substate +9): 9 = 59DFF0(param, workspace)
// the character select, 15 = 5A33C0 the NPC screen (from the extra slot; back returns to
// 9); OK leaves 10 or 11 (partner choice) with 2F51C8 character, 2F51CC costume, 2F51D0 NPC
// id (one-based, 0 for a character); back from 9 leaves 8. Input: workspace +C/+E/+10
// (300798, 300790, 3007A8 | +E), as its controller 59CA90 does. Unlike File #1 the states
// do not draw: they register per-frame callbacks (13B080 / 13B0F0, run by 13B1A0 with the
// network overlay in the slot), here kept apart and run after each update.
//
// Both overlays load at 58D000. The selection's image (58D000-5B7D80: code, data and its
// globals; its 256 KB buffer at 5B7D50 belongs to other screens) is copied when the game
// loads it (title menu). While a selection runs it sits in the network overlay's code
// bytes (58D080-623440, never read by the recompiled code), followed by the item texts
// and the workspace (5B8000-620000) and this file's scratch (620000). The runtime resolves
// the slot as overlay 2 only on this thread and only during those calls
// (ps2SetThreadOverlayOverride). What the selection touches is restored when it ends:
// those bytes, the setup block 2F51C0-2F5200, the item text and event list pointers
// (300A14 / 300A10) and the part of the load buffer below the lobby's work at +2FF000.
// The goal details (Info) are not offered: they need the event list, which is not loaded.
// Around it: the overlay records are cleared (58EB20), channel 0 released (58F460), "start"
// sound bank (15BC90) and font 6 (1404F0); afterwards font 7, the lobby banks (15CD30),
// lobby music (58F410(3)) and the view (5EA580) come back. Network traffic keeps running:
// only the RULE / enter-room input handler is replaced while the selection is open.
#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "recomp/overrides/reo_overlay_strings.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

void ps2SetThreadOverlayOverride(uint32_t base, uint32_t overlayId);   // ps2_runtime.cpp (SDK patch 0137)

void sub_00134BC0_0x134bc0(uint8_t*, R5900Context*, PS2Runtime*);
void sub_001E0600_0x1e0600(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0013B080_0x13b080(uint8_t*, R5900Context*, PS2Runtime*);
void sub_0013B0F0_0x13b0f0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005E70A0_0x5e70a0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005E7700_0x5e7700(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005E7FF0_0x5e7ff0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0060B260_0x60b260(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005EA9A0_0x5ea9a0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005EB6C0_0x5eb6c0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_005EB0C0_0x5eb0c0(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00608820_0x608820(uint8_t*, R5900Context*, PS2Runtime*);
void o3_00615570_0x615570(uint8_t*, R5900Context*, PS2Runtime*);
void o3_0058F250_0x58f250(uint8_t*, R5900Context*, PS2Runtime*);
void o1_0059EC30_0x59ec30(uint8_t*, R5900Context*, PS2Runtime*);
void o1_0059C590_0x59c590(uint8_t*, R5900Context*, PS2Runtime*);

namespace reo_online_character_select {
namespace {
constexpr uint32_t RamBytes = 0x02000000;
constexpr uint32_t OverlayBase = 0x58D000, OverlayMagic = 0x336F574D;
constexpr uint32_t SelectOverlay = 2, NetworkOverlay = 4;
constexpr uint32_t SubOverlayBase = 0x38C400, SubOverlay = 1;   // o0: movies, NPC table
constexpr uint32_t ImageHeader = 0x80, ImageEnd = 0x5B7D80;    // overlay 2 up to its globals
constexpr uint32_t NetworkCodeEnd = 0x623440;
constexpr uint32_t SelectArea = 0x5B8000, SelectAreaEnd = 0x620000;   // item texts + workspace
constexpr uint32_t Scratch = 0x620000;                                 // network overlay code bytes
constexpr uint32_t LabelAddress = Scratch, ParamAddress = Scratch + 0x40;
// The stats panel's box and strings: in the selection overlay's own code bytes (inside
// 5AE950-5AF430, never read by the recompiled code), so that single player can use them too.
constexpr uint32_t BoxRecord = 0x5AEC00, BoxHandle = 0x5AEC50, PanelText = 0x5AEC60, PanelTextEnd = 0x5AEE00;
constexpr char Label[] = "Character Select";
constexpr int32_t LabelX = 320 - int32_t(sizeof(Label) - 1) * 9 / 2;   // 9 px per glyph

constexpr uint32_t Room = 0x6E2ED0;
constexpr uint32_t RoomChoice = 0x4, RoomScenario = 0x6, RoomCount = 0xA, RoomStep = 0xF, RoomSub = 0x10,
    RoomView = 0x11, RoomEntries = 0x1A, RoomField = 0x908, RoomEnterField = 0x909;
constexpr uint8_t FieldCharacter = 9, FieldFinish = 0xA;
constexpr uint32_t PanelPieceAddress = 0x634D7C;   // panel chain 634CA0, piece 11 (scenario box end)
constexpr uint8_t PanelPiece[8] = {0x01, 0x03, 0x00, 0x00, 0x48, 0x02, 0x30, 0x01};
constexpr uint32_t CharacterLabel = 0x63F658, RowY = 0x152, ButtonY = 0x16E,
    CharacterNameX = 0x148, FinishX = 0x125, EnterX = 0x113;
constexpr uint32_t NpcTable = 0x3A3D70;   // 12-byte entries: half +0 id - 1, byte +2 base character
constexpr uint32_t NpcCount = 93;
constexpr uint32_t MainNames = 0x218AD0, NpcNames = 0x219690;   // by character, by NPC table index

constexpr uint32_t WorkspaceBuffer = 0x3009BC, LoadBufferPointer = 0x30099C;
constexpr uint32_t LoadBufferUsed = 0x2FF000;   // the lobby keeps its work at +2FF000
constexpr uint32_t WorkspaceGlobal = 0x5B7D30, WorkspaceBytes = 0xAD00;
constexpr uint32_t ItemTextPointer = 0x300A14, EventListPointer = 0x300A10;
constexpr uint32_t SetupBlock = 0x2F51C0, SetupBytes = 0x40;
constexpr uint32_t SetupScenario = 0x2F51C6, SetupCharacter = 0x2F51C8, SetupCostume = 0x2F51CC,
    SetupNpc = 0x2F51D0;
constexpr uint32_t PadHeld = 0x300798, PadPressed = 0x300790, PadRepeat = 0x3007A8;
constexpr uint32_t WsState = 0x8, WsSub = 0x9, WsSub2 = 0xA, WsHeld = 0xC, WsPressed = 0xE, WsRepeat = 0x10,
    WsScenarios = 0xBC, WsScenarioCount = 0x260, WsScenarioIndex = 0x264, WsCostumes = 0x7914,
    WsTypeNpcs = 0x8740, WsTypeCounts = 0x8B40;
constexpr uint8_t StateBack = 8, StateCharacter = 9, StateDone = 10, StatePartners = 11, StateNpc = 15;
constexpr uint8_t StatePartnerSelect = 10;   // single player: the partners, chosen like the character
constexpr uint16_t ButtonOk = 0x10, ButtonInfo = 0x20;
constexpr uint32_t ParamSlot = 0xC, ParamVariant = 0xD;
constexpr uint8_t ExtraSlot = 8;

// Guest functions called here.
constexpr uint32_t SetupInit = 0x59BC60, SetupBuild = 0x59BDA0, CharacterSelect = 0x59DFF0,
    NpcSelect = 0x5A33C0, SetupRelease = 0x59CA60, SpriteBatch = 0x5A3DF0;              // overlay 2
constexpr uint32_t ClearRecords = 0x58EB20, ReleaseChannel0 = 0x58F460, StartChannel0 = 0x58F410,
    BuildView = 0x5EA580, MemberPlays = 0x5E83D0;                                       // overlay 4
constexpr uint32_t PlaySelectMovie = 0x3975F0, MovieStatus = 0x3974A0, StopMovie = 0x396FE0;   // overlay 1
constexpr uint32_t LoadItemText = 0x157F60, LoadStartBank = 0x15BC90, LoadFont = 0x1404F0,
    LoadLobbyBanks = 0x15CD30, StartStream = 0x145870, Transition = 0x147AD0, ClearTransition = 0x147BB0,
    Sound = 0x144050;
constexpr uint32_t LobbyMusic = 3;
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
void set32(uint8_t* rdram, uint32_t address, uint32_t v) { std::memcpy(rdram + address, &v, 4); }
bool overlayLoaded(const uint8_t* rdram, uint32_t base, uint32_t id) {
    return get32(rdram, base) == OverlayMagic && get32(rdram, base + 4) == id;
}

// A call into the selection's overlay is running on this thread (its frame callbacks are
// kept here then, see addCallback).
thread_local bool inSelection = false;

// Runs a guest function to its return, as the dispatcher would, and gives back v0.
// Registers are restored afterwards; overlayId selects the 58D000 slot for this thread.
struct OverlayScope {   // the override never outlives the call, even if it throws
    explicit OverlayScope(uint32_t id) : active(id != 0), outer(inSelection) {
        if (!active) return;
        ps2SetThreadOverlayOverride(OverlayBase, id);
        inSelection = id == SelectOverlay;
    }
    ~OverlayScope() {
        if (!active) return;
        ps2SetThreadOverlayOverride(outer ? OverlayBase : 0, outer ? SelectOverlay : 0);
        inSelection = outer;
    }
    bool active, outer;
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
        unsigned steps = 0;
        while (ctx->pc != ReturnSentinel && ctx->pc != 0 && steps++ < 4000000)
            runtime->lookupFunction(ctx->pc)(rdram, ctx, runtime);
    }
    const uint32_t result = GPR_U32(ctx, 2);
    saved.restore(ctx);
    return result;
}

// Graphics pools (256 records each) and the asset registry, as in File #1. The selection
// registers 35 textures; a full pool is not refused by the original code (1EB680 / 1EB950
// then return 257), so check first.
constexpr uint32_t TexturePool = 0x3515D0, PalettePool = 0x34DDD0, PoolStride = 56, PoolActive = 0x34;
constexpr uint32_t AssetRegistry = 0x3042A0, AssetStride = 16;
constexpr unsigned SelectionTextures = 35;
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
const char* selectionCall = nullptr;   // what the selection is running, for the guard's log

// 1E0600(packed handle, ...) turns a texture (low 16 bits) and palette (high 16) into GS
// state without bounding the handles (File #1: 1984D0); such a handle is refused the way
// the original refuses a texture that is not resident (v0 0).
unsigned refusedHandles = 0;
void textureState(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t handle = GPR_U32(ctx, 4);
    const uint32_t texture = handle & 0xFFFF, palette = handle >> 16;
    const uint32_t record = TexturePool + (texture ? texture - 1 : 0) * PoolStride;
    const bool bad = texture > 256 || palette > 256 ||
                     (texture && rdram[record + PoolActive] && get32(rdram, record + 0x30) > 8);
    if (!bad) { sub_001E0600_0x1e0600(rdram, ctx, runtime); return; }
    if (refusedHandles++ < 16)
        std::fprintf(stderr, "[CHAR-SELECT] texture state refused: handle %08x from %08x during %s\n", handle,
                     GPR_U32(ctx, 31), selectionCall ? selectionCall : "the game");
    SET_GPR_U32(ctx, 2, 0);
    ctx->pc = GPR_U32(ctx, 31);
}

std::vector<uint8_t> selectImage;   // overlay 2 as loaded (guest thread only)
bool panelPatched = false;

// The selection's per-frame callbacks (13B080 / 13B0F0 from its own code).
std::vector<uint32_t> frameCallbacks;
void addCallback(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (!inSelection) { sub_0013B080_0x13b080(rdram, ctx, runtime); return; }
    const uint32_t fn = GPR_U32(ctx, 4);
    if (std::find(frameCallbacks.begin(), frameCallbacks.end(), fn) == frameCallbacks.end() &&
        frameCallbacks.size() < 8)
        frameCallbacks.push_back(fn);
    ctx->pc = GPR_U32(ctx, 31);
}
void removeCallback(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (!inSelection) { sub_0013B0F0_0x13b0f0(rdram, ctx, runtime); return; }
    const uint32_t fn = GPR_U32(ctx, 4);
    frameCallbacks.erase(std::remove(frameCallbacks.begin(), frameCallbacks.end(), fn), frameCallbacks.end());
    ctx->pc = GPR_U32(ctx, 31);
}

// Room context helpers.
uint8_t room8(const uint8_t* rdram, uint32_t offset) { return rdram[Room + offset]; }
struct Choice { uint8_t kind = 0, costume = 0, id = 0; };
int findEntry(const uint8_t* rdram, const Choice& c) {
    const int count = int16_t(get16(rdram, Room + RoomCount));
    for (int i = 0; i < count && i < 256; ++i) {
        const uint32_t e = Room + RoomEntries + 4u * uint32_t(i);
        if (rdram[e] != c.kind || rdram[e + 2] != c.id) continue;
        if (c.kind == 0 && rdram[e + 1] != c.costume) continue;
        return i;
    }
    return -1;
}

enum class Kind { None, Create, Enter };
struct Session {
    Kind kind = Kind::None;
    bool running = false;   // false while the selection movie starts
    int timer = 0, missed = 0;
    uint16_t lastStep = 0xFFFF;
    bool handled = false;
    uint32_t workspace = 0, itemText = 0, eventList = 0;
    uint8_t view = 0;
    std::vector<uint8_t> code, setup;
} session;

// The NPC table index the NPC screen highlights (-1: none).
int highlightedNpc(const uint8_t* rdram, uint32_t ws, uint32_t param) {
    const uint8_t type = rdram[param + ParamSlot], index = rdram[param + ParamVariant];
    if (type >= 8) return -1;
    const uint32_t count = get32(rdram, ws + WsTypeCounts + 4u * type);
    if (index >= count || count > 32) return -1;
    const uint32_t npc = get32(rdram, ws + WsTypeNpcs + 128u * type + 4u * index);
    return npc < NpcCount ? int(npc) : -1;
}
// The selection's current highlight as a room entry (input substate of states 9 and 15).
bool highlighted(const uint8_t* rdram, Choice& out) {
    const uint32_t ws = session.workspace;
    const uint8_t state = rdram[ws + WsState];
    if (state == StateCharacter) {
        const uint8_t slot = rdram[ParamAddress + ParamSlot], variant = rdram[ParamAddress + ParamVariant];
        if (slot >= ExtraSlot || variant >= 8) return false;
        const int32_t costume = int32_t(get32(rdram, ws + WsCostumes + 32u * slot + 4u * variant));
        out = {0, uint8_t(costume < 0 ? 0 : costume), slot};
        return true;
    }
    if (state == StateNpc) {
        const int npc = highlightedNpc(rdram, ws, ParamAddress);
        if (npc < 0) return false;
        out = {1, 0, uint8_t(get16(rdram, NpcTable + 12u * uint32_t(npc)) + 1)};
        return true;
    }
    return false;
}
// What OK left in the setup block, as a room entry.
Choice confirmed(const uint8_t* rdram) {
    const uint16_t npc = get16(rdram, SetupNpc);
    if (npc) return {1, 0, uint8_t(npc)};
    return {0, rdram[SetupCostume], rdram[SetupCharacter]};
}

// The NPC screen lists every unlocked NPC under its base character (59C590: unlock mask
// 2FEEB0). A room's entries (5EBFA0) use the same mask and, originally, the scenario's NPC
// mask too; that mask now reads as all set (scenarioNpcMask), so a room offers every
// unlocked NPC. Should an NPC still be missing from the room, it is dropped from those lists
// here instead of being refused on OK, as the game itself drops an NPC from them (5A3320);
// a character left without NPCs is skipped by the NPC screen (5A3220), as in single player
// with few unlocks, and the extra slot counts what remains (59C490). The lists are rebuilt
// each time the character screen starts (59DFF0 substate 0 -> 5A0380 -> 59C590), so the
// builder is hooked (npcLists).
void limitNpcs(uint8_t* rdram, uint32_t ws) {
    unsigned kept = 0, dropped = 0;
    for (uint32_t type = 0; type < 8; ++type) {
        const uint32_t countAt = ws + WsTypeCounts + 4 * type, list = ws + WsTypeNpcs + 128 * type;
        const uint32_t count = std::min<uint32_t>(get32(rdram, countAt), 32);
        uint32_t out = 0;
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t npc = get32(rdram, list + 4 * k);
            const Choice entry{1, 0, uint8_t(npc < 0x80 ? get16(rdram, NpcTable + 12 * npc) + 1 : 0)};
            if (npc >= 0x80 || findEntry(rdram, entry) < 0) { ++dropped; continue; }
            set32(rdram, list + 4 * out++, npc);
        }
        for (uint32_t k = out; k < 32; ++k) set32(rdram, list + 4 * k, 0xFFFFFFFFu);
        set32(rdram, countAt, out);
        kept += out;
    }
    if (verbose()) std::fprintf(stderr, "[CHAR-SELECT] NPC screen: %u NPCs the room offers, %u it does not\n", kept, dropped);
}

void restoreBytes(uint8_t* rdram, uint32_t address, const std::vector<uint8_t>& bytes) {
    if (!bytes.empty()) std::memcpy(rdram + address, bytes.data(), bytes.size());
}

bool start(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, Kind kind) {
    const uint32_t load = get32(rdram, LoadBufferPointer);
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
        std::fprintf(stderr, "[CHAR-SELECT] not opened: %s; the room keeps its character\n", why);
        return false;
    }
    const auto begin = std::chrono::steady_clock::now();
    const uint32_t itemText = get32(rdram, ItemTextPointer), eventList = get32(rdram, EventListPointer);
    std::vector<uint8_t> loadArea(rdram + load, rdram + load + LoadBufferUsed);
    // The item texts go in front of the workspace: their size first (loaded in the load
    // buffer, restored below), so that both fit in the space they get here.
    const uint32_t itemBytes = callGuest(rdram, ctx, runtime, LoadItemText, {load});
    const uint32_t workspace = (SelectArea + itemBytes + 0x3F) & ~0x3Fu;
    if (itemBytes == 0 || itemBytes > SelectAreaEnd - SelectArea || workspace + WorkspaceBytes > SelectAreaEnd) {
        std::memcpy(rdram + load, loadArea.data(), loadArea.size());
        set32(rdram, ItemTextPointer, itemText);
        std::fprintf(stderr, "[CHAR-SELECT] not opened: item texts of %u bytes do not fit; the room keeps its "
                     "character\n", itemBytes);
        return false;
    }

    session = {};
    session.kind = kind;
    session.workspace = workspace;
    session.itemText = itemText;
    session.eventList = eventList;
    session.view = room8(rdram, RoomView);
    session.code.assign(rdram + OverlayBase + ImageHeader, rdram + NetworkCodeEnd);
    session.setup.assign(rdram + SetupBlock, rdram + SetupBlock + SetupBytes);
    frameCallbacks.clear();

    std::memcpy(rdram + OverlayBase + ImageHeader, selectImage.data() + ImageHeader,
                ImageEnd - OverlayBase - ImageHeader);
    std::memset(rdram + ParamAddress, 0, 0x40);
    callGuest(rdram, ctx, runtime, ClearRecords);
    callGuest(rdram, ctx, runtime, ReleaseChannel0);
    callGuest(rdram, ctx, runtime, LoadStartBank);
    callGuest(rdram, ctx, runtime, LoadFont, {6});
    selectionCall = "loading its textures (59BC60)";
    const uint32_t buffer = get32(rdram, WorkspaceBuffer);
    set32(rdram, WorkspaceBuffer, SelectArea);
    callGuest(rdram, ctx, runtime, SetupInit, {ParamAddress}, SelectOverlay);
    set32(rdram, WorkspaceBuffer, buffer);
    std::memcpy(rdram + load, loadArea.data(), loadArea.size());   // textures are in the heap now
    set32(rdram, EventListPointer, 0);   // not loaded: its readers then return no text
    const uint32_t placed = get32(rdram, WorkspaceGlobal);
    if (verbose() || placed != workspace) {
        const PoolUse after = freeSlots(rdram);
        std::fprintf(stderr, "[CHAR-SELECT] selection textures loaded: free textures %u, palettes %u, assets %u; "
                     "item texts %u bytes, workspace %08x (expected %08x)\n", after.textures, after.palettes,
                     after.assets, itemBytes, placed, workspace);
    }
    rdram[SetupScenario] = uint8_t(get16(rdram, Room + RoomScenario));
    selectionCall = "building its records (59BDA0)";
    callGuest(rdram, ctx, runtime, SetupBuild, {ParamAddress}, SelectOverlay);
    selectionCall = nullptr;
    // The scenario list entry of the room's scenario (the screen shows that scenario).
    const uint32_t scenarios = get32(rdram, workspace + WsScenarioCount);
    for (uint32_t i = 0; i < scenarios && i < 35; ++i)
        if (get32(rdram, workspace + WsScenarios + 4 * i) == rdram[SetupScenario]) {
            set32(rdram, workspace + WsScenarioIndex, i);
            break;
        }
    rdram[workspace + WsState] = StateCharacter;
    rdram[workspace + WsSub] = 0;
    rdram[workspace + WsSub2] = 0;
    callGuest(rdram, ctx, runtime, PlaySelectMovie);
    session.timer = 150;   // as 59CA90 state 7: up to 150 updates for the movie
    if (verbose()) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::fprintf(stderr, "[CHAR-SELECT] opened for %s (entry %d of %d, scenario %u) in %.1f ms; workspace %08x, "
                     "load buffer %08x\n", kind == Kind::Create ? "a new room" : "entering a room",
                     int(int16_t(get16(rdram, Room + RoomChoice))), int(int16_t(get16(rdram, Room + RoomCount))),
                     rdram[SetupScenario], ms, workspace, load);
    }
    return true;
}

// Leaves the selection: everything it changed comes back. rebuild = the room screen is
// still the current one (otherwise the network flow moved on, e.g. an error notice).
void finish(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, bool rebuild) {
    callGuest(rdram, ctx, runtime, SetupRelease, {ParamAddress}, SelectOverlay);
    callGuest(rdram, ctx, runtime, StopMovie);
    frameCallbacks.clear();
    restoreBytes(rdram, OverlayBase + ImageHeader, session.code);
    restoreBytes(rdram, SetupBlock, session.setup);
    set32(rdram, ItemTextPointer, session.itemText);
    set32(rdram, EventListPointer, session.eventList);
    callGuest(rdram, ctx, runtime, ClearTransition);
    callGuest(rdram, ctx, runtime, LoadFont, {7});
    callGuest(rdram, ctx, runtime, LoadLobbyBanks);
    callGuest(rdram, ctx, runtime, ReleaseChannel0);
    callGuest(rdram, ctx, runtime, StartChannel0, {LobbyMusic});
    if (rebuild)
        callGuest(rdram, ctx, runtime, BuildView, {session.kind == Kind::Create ? 2u : uint32_t(int8_t(session.view))});
    session.kind = Kind::None;
    session.code.clear();
    session.setup.clear();
}

// Stats panel, over the lower right of the large portrait (as in File #1). Values from
// Cojika's File #2 NPC Statistics Guide (GameFAQs): Vitality, Infection = minutes until
// 100% (100 / virus rate), Speed (movement), Attack (attack power), HP (starting
// condition), Items (starting item). Characters the guide does not list (File #1 and
// File #3 NPCs) use the obsrv.org wiki's Character Statistics, as File #1 does (their
// speed in m/s). Keyed by the game's names (tables 218AD0 / 219690).
struct Stats { const char *name, *vitality, *infection, *speed, *attack, *hp, *items; };
constexpr Stats CharacterStats[] = {
    {"Kevin", "2300", "84 min", "105%", "100%", "FINE", ".45 Auto Magazine"},
    {"Mark", "3000", "76 min", "88%", "100%", "FINE", "Handgun Magazine"},
    {"Jim", "1800", "71 min", "88%", "100%", "FINE", "Lucky Coin"},
    {"George", "2100", "96 min", "87%", "100%", "FINE", "Capsule Shooter"},
    {"David", "2000", "96 min", "96%", "100%", "FINE", "Lighter"},
    {"Alyssa", "2000", "112 min", "93%", "100%", "FINE", "Stun Gun"},
    {"Yoko", "1300", "128 min", "76%", "100%", "FINE", "Buddhist Charm"},
    {"Cindy", "1500", "112 min", "89%", "100%", "FINE", "Bandage"},
    {"Karl", "3400", "97 min", "100%", "118%", "FINE", "First Aid Spray"},
    {"Dustin", "2500", "84 min", "90%", "121%", "FINE", "Handgun Rounds (15)"},
    {"Raymond", "2400", "84 min", "100%", "102%", "FINE", "Handgun Rounds (30)"},
    {"Rodney", "1400", "84 min", "100%", "94%", "FINE", "Red Herb"},
    {"Danny", "2500", "127 min", "90%", "112%", "FINE", "Iron Pipe"},
    {"Danny.B", "3200", "84 min", "70%", "116%", "FINE", "First Aid Spray"},
    {"Luke", "2500", "70 min", "100%", "110%", "FINE", "First Aid Spray"},
    {"Al.B", "1600", "96 min", "100%", "114%", "FINE", "Mixed Herb (G+G+G)"},
    {"Mr.Red", "700", "53 min", "50%", "150%", "DANGER", "None"},
    {"Bob", "3000", "64 min", "75%", "98%", "DANGER", "Handgun Rounds (15)"},
    {"Don", "2300", "86 min", "84%", "87%", "FINE", "Handgun Rounds (10)"},
    {"Aaron", "3100", "76 min", "75%", "121%", "FINE", "Handgun Rounds (15)"},
    {"Elliott", "2800", "76 min", "75%", "119%", "FINE", "Iron Pipe"},
    {"Tony", "2650", "64 min", "75%", "91%", "DANGER", "Iron Pipe"},
    {"Arnold", "3200", "76 min", "59%", "122%", "FINE", "Iron Pipe"},
    {"Marvin", "2250", "64 min", "100%", "100%", "FINE", "Hemostat (1)"},
    {"Axeman", "3250", "64 min", "84%", "138%", "FINE", "Iron Pipe"},
    {"Gill", "1500", "55 min", "86%", "96%", "FINE", "Mixed Herb (G+R)"},
    {"Gill.B", "2100", "63 min", "94%", "97%", "FINE", "Mixed Herb (G+R)"},
    {"Austin", "2350", "76 min", "83%", "88%", "FINE", "Iron Pipe"},
    {"Mr.Gold", "3800", "152 min", "100%", "150%", "FINE", "None"},
    {"Peter", "2200", "105 min", "82%", "118%", "FINE", "Anti-Virus (1)"},
    {"Andy", "2100", "70 min", "89%", "83%", "DANGER", "Iron Pipe"},
    {"Jean", "2750", "80 min", "81%", "92%", "FINE", "Blue Herb"},
    {"Samuel", "2750", "70 min", "98%", "118%", "FINE", "Iron Pipe"},
    {"Will", "1500", "60 min", "98%", "97%", "FINE", "Recovery Med. (1)"},
    {"Kurt.B", "2150", "60 min", "89%", "97%", "DANGER", "Hemostat (1)"},
    {"Mr.Green", "3500", "44 min", "84%", "100%", "FINE", "None"},
    {"Greg", "3500", "108 min", "90%", "85%", "FINE", "Anti-Virus (3)"},
    {"Hursh", "2300", "80 min", "89%", "90%", "DANGER", "Hemostat (1)"},
    {"Frank", "2600", "80 min", "94%", "91%", "DANGER", "Anti-Virus (3)"},
    {"Sean", "3100", "80 min", "61%", "112%", "FINE", "Iron Pipe"},
    {"Nicolas", "2400", "109 min", "96%", "96%", "FINE", "Mixed Herb (G+R)"},
    {"Ethan", "1400", "109 min", "79%", "88%", "FINE", "First Aid Spray"},
    {"Howard", "2100", "80 min", "89%", "110%", "FINE", "Antidote (1)"},
    {"Issac", "2700", "141 min", "98%", "113%", "FINE", "Hemostat (1)"},
    {"Frost", "2600", "109 min", "60%", "96%", "FINE", "Blue Herb"},
    {"Frost.B", "1900", "96 min", "84%", "100%", "FINE", "Mixed Herb (G+R)"},
    {"Fred", "1400", "96 min", "89%", "100%", "FINE", "Blue Herb"},
    {"Arthur", "1400", "109 min", "97%", "100%", "FINE", "Green Herb"},
    {"Dorian", "2200", "109 min", "88%", "105%", "FINE", "Blue Herb"},
    {"Harry", "1600", "96 min", "61%", "84%", "FINE", "Blue Herb"},
    {"Al", "2150", "96 min", "87%", "87%", "FINE", "Recovery Med. (1)"},
    {"Al.C", "2350", "96 min", "87%", "100%", "FINE", "Mixed Herb (G+G+G)"},
    {"Len", "2700", "140 min", "95%", "111%", "FINE", "Recovery Med. (3)"},
    {"Carter", "2200", "109 min", "82%", "92%", "FINE", "Anti-Virus (1)"},
    {"Kurt", "2200", "80 min", "87%", "100%", "FINE", "Iron Pipe"},
    {"Patrick", "2100", "96 min", "96%", "100%", "FINE", "Blue Herb"},
    {"Mr.Blue", "700", "192 min", "94%", "80%", "FINE", "None"},
    {"Eric", "1500", "109 min", "94%", "115%", "FINE", "Handgun Rounds (20)"},
    {"Ben", "2400", "96 min", "95%", "107%", "FINE", "Green Herb"},
    {"Nathan", "2500", "109 min", "95%", "112%", "FINE", "Mixed Herb (G+G+G)"},
    {"Rodrigez", "3440", "141 min", "82%", "118%", "FINE", "Green Herb"},
    {"Lloyd", "2450", "96 min", "95%", "95%", "FINE", "Mixed Herb (G+B)"},
    {"Philip", "2600", "96 min", "91%", "97%", "FINE", "Recovery Med. (1)"},
    {"Mr.Black", "3440", "192 min", "55%", "132%", "DANGER", "None"},
    {"Monica", "1400", "128 min", "95%", "98%", "FINE", "Mixed Herb (G+R+B)"},
    {"Rita", "2850", "128 min", "96%", "113%", "FINE", "Handgun Rounds (15)"},
    {"Elena", "2500", "70 min", "96%", "84%", "FINE", "Recovery Med. (1)"},
    {"Regan", "2350", "128 min", "94%", "100%", "FINE", "Antidote (1)"},
    {"Ms.White", "750", "70 min", "100%", "135%", "FINE", "None"},
    {"Yoko.Z", "2700", "80 min", "69%", "94%", "FINE", "Anti-Virus (3)"},
    {"Regan.B", "2200", "80 min", "81%", "82%", "DANGER", "Hemostat (1)"},
    {"Ms.Peach", "3950", "263 min", "73%", "100%", "DANGER", "None"},
    {"Kathy", "1400", "125 min", "89%", "97%", "FINE", "Mixed Herb (G+R+B)"},   // infection: obsrv
    {"Linda", "1600", "112 min", "91%", "96%", "FINE", "Recovery Med. (3)"},
    {"Dorothy", "3300", "93 min", "90%", "83%", "FINE", "Blue Herb"},
    {"Ms.Water", "3950", "262 min", "96%", "75%", "FINE", "None"},
    // Not in the guide: obsrv.org (File #1's table).
    {"Mac", "2000-2500", "96 min", "2.88 m/s", "110%", "FINE", "Hemostat (1)"},
    {"Conrad", "1300-1600", "84 min", "2.96 m/s", "100%", "FINE", "Antidote (1)"},
    {"Hunk.B", "2000-2500", "70 min", "2.98 m/s", "130%", "FINE", "Handgun Rounds (30)"},
    {"Hunk", "3100-3500", "70 min", "2.69 m/s", "130%", "FINE", "First Aid Spray"},
    {"Miguel", "2000-2500", "84 min", "2.98 m/s", "105%", "FINE", "Handgun Rounds (20)"},
    {"Matt", "1300-1600", "96 min", "2.57 m/s", "97%", "FINE", "Red Herb"},
    {"Billy", "2000-2500", "70 min", "3.01 m/s", "82%", "FINE", "Recovery Pill (1)"},
    {"Clint", "2600-3000", "85 min", "2.72 m/s", "110%", "FINE", "First Aid Spray"},
    {"Bone", "1300-1600", "70 min", "2.98 m/s", "100%", "FINE", "Mixed Herb (G+R+B)"},
    {"Roger", "2000-2500", "96 min", "2.84 m/s", "100%", "FINE", "Mixed Herb (G+G)"},
    {"Jake", "900-1200", "106 min", "2.65 m/s", "87%", "FINE", "Mixed Herb (G+R+B)"},
    {"Gary", "2000-2500", "137 min", "2.34 m/s", "99%", "FINE", "First Aid Spray"},
    {"Gary.B", "2000-2500", "106 min", "2.34 m/s", "100%", "DANGER", "Iron Pipe"},
    {"Richard", "2600-3000", "96 min", "2.62 m/s", "100%", "FINE", "Mixed Herb (G+R)"},
    {"Micky", "1300-1600", "70 min", "2.18 m/s", "93%", "FINE", "Hemostat (1)"},
    {"Keith", "2600-3000", "96 min", "2.67 m/s", "92%", "FINE", "Recovery Pill (3)"},
    {"Mary", "2000-2500", "159 min", "2.41 m/s", "97%", "FINE", "Recovery Pill (1)"},
    {"Kate", "2000-2500", "112 min", "2.90 m/s", "89%", "FINE", "Mixed Herb (G+G)"},
    {"Ginger", "2600-3000", "93 min", "2.46 m/s", "113%", "FINE", "Mixed Herb (G+G)"},
    {"Laura", "1300-1600", "125 min", "2.84 m/s", "100%", "FINE", "First Aid Spray"},
    {"Amelia", "2000-2500", "80 min", "2.43 m/s", "100%", "FINE", "Red Herb"},
    {"Chuck", "1300-1600", "78 min", "2.81 m/s", "100%", "FINE", "Mixed Herb (G+R)"},
    {"Matthew", "2000-2500", "70 min", "2.63 m/s", "100%", "FINE", "Iron Pipe"},
    {"Robert", "2600-3000", "96 min", "2.78 m/s", "109%", "FINE", "Mixed Herb (G+B)"},
    {"Derek", "2000-2500", "58 min", "2.55 m/s", "109%", "DANGER", "Iron Pipe"},
};
constexpr uint32_t TextOrder = 0x140F80, TextPalette = 0x140FB0, TextSize = 0x140F40, TextColor = 0x140FC0,
    TextCursor = 0x140F60, TextDraw = 0x141000;

// The highlighted character's game name: a character (states 9 and 10) or an NPC (15).
bool highlightedName(const uint8_t* rdram, uint32_t ws, uint32_t param, std::string& name) {
    uint32_t table = 0;
    if (rdram[ws + WsState] != StateNpc) {
        const uint8_t slot = rdram[param + ParamSlot];
        if (slot >= ExtraSlot) return false;
        table = MainNames + 4u * slot;
    } else {
        const int npc = highlightedNpc(rdram, ws, param);
        if (npc < 0) return false;
        table = NpcNames + 4u * uint32_t(npc);
    }
    const uint32_t text = get32(rdram, table);
    if (!inRam(text, 16)) return false;
    name.clear();
    for (uint32_t i = 0; i < 15 && rdram[text + i]; ++i) name.push_back(char(rdram[text + i]));
    return !name.empty();
}

// ws / param: the selection's workspace and parameter block (single player: its own).
void drawStats(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime, uint32_t ws, uint32_t param) {
    const uint8_t state = rdram[ws + WsState], sub = rdram[ws + WsSub];
    if ((state != StateCharacter && state != StatePartnerSelect && state != StateNpc) || sub < 1 || sub > 2)
        return;   // input, slot change
    std::string name;
    if (!highlightedName(rdram, ws, param, name)) return;
    static constexpr Stats Unknown = {"", "?", "?", "?", "?", "?", "?"};
    const Stats* stats = &Unknown;
    for (const Stats& s : CharacterStats)
        if (name == s.name) { stats = &s; break; }
    // Dark translucent box behind the text (a solid sprite: 5A3DF0 with a null texture,
    // mode 0 = alpha blend), so the text needs no outline (the font's per-frame glyph
    // budget is shared with the whole screen).
    std::memset(rdram + BoxRecord, 0, 0x48);
    std::memset(rdram + BoxHandle, 0, 4);
    set16(rdram, BoxRecord + 0, 1);
    set16(rdram, BoxRecord + 2, 1);
    set16(rdram, BoxRecord + 0x3C, 392);
    set16(rdram, BoxRecord + 0x3E, 292);
    set16(rdram, BoxRecord + 0x40, 244);
    set16(rdram, BoxRecord + 0x42, 100);
    set32(rdram, BoxRecord + 0x44, 0x58000000u);
    callGuest(rdram, ctx, runtime, SpriteBatch, {BoxHandle - 0x8F8, BoxRecord, 1}, SelectOverlay);
    const char* lines[6][2] = {{"Vitality", stats->vitality}, {"Infection", stats->infection},
                               {"Speed", stats->speed}, {"Attack", stats->attack},
                               {"HP", stats->hp}, {"Items", stats->items}};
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
            callGuest(rdram, ctx, runtime, StartStream, {0, 0, 0});   // selection music, as 59CA90 state 7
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
    const uint8_t state = rdram[ws + WsState];
    Choice choice;
    if (rdram[ws + WsSub] == 1 && (pressed & ButtonOk) && highlighted(rdram, choice)) {
        // Only what the room offers: the scenario's characters, and none a member plays.
        const int entry = findEntry(rdram, choice);
        const bool memberPlays = entry >= 0 && session.kind == Kind::Enter &&
                                 callGuest(rdram, ctx, runtime, MemberPlays, {Room, uint32_t(entry)}) != 0;
        if (entry < 0 || memberPlays) {
            pressed &= uint16_t(~ButtonOk);
            callGuest(rdram, ctx, runtime, Sound, {1});
            if (verbose())
                std::fprintf(stderr, "[CHAR-SELECT] refused: %s (kind %u costume %u id %u)\n",
                             entry < 0 ? "the room does not offer it" : "a member already plays that character",
                             choice.kind, choice.costume, choice.id);
        }
    }
    set16(rdram, ws + WsPressed, pressed);
    set16(rdram, ws + WsRepeat, uint16_t(get16(rdram, PadRepeat) | pressed));
    selectionCall = "a selection update";
    if (state == StateCharacter) callGuest(rdram, ctx, runtime, CharacterSelect, {ParamAddress, ws}, SelectOverlay);
    else if (state == StateNpc) callGuest(rdram, ctx, runtime, NpcSelect, {ParamAddress, ws}, SelectOverlay);
    const uint8_t now = rdram[ws + WsState];
    if (now == StateCharacter || now == StateNpc) {
        selectionCall = "drawing the selection";
        const std::vector<uint32_t> callbacks = frameCallbacks;
        for (uint32_t fn : callbacks) callGuest(rdram, ctx, runtime, fn, {}, SelectOverlay);
        drawStats(rdram, ctx, runtime, ws, ParamAddress);
    }
    selectionCall = nullptr;
    if (now == StateCharacter || now == StateNpc) return;
    const Kind kind = session.kind;
    const bool ok = now == StateDone || now == StatePartners;
    const Choice picked = confirmed(rdram);
    const int entry = ok ? findEntry(rdram, picked) : -1;
    finish(rdram, ctx, runtime, true);
    if (verbose())
        std::fprintf(stderr, "[CHAR-SELECT] %s (state %u): kind %u costume %u id %u -> entry %d\n",
                     ok ? "OK" : "back", now, picked.kind, picked.costume, picked.id, entry);
    if (entry < 0) return;   // back (or an entry the room list lacks): stay on the room screen
    set16(rdram, Room + RoomChoice, uint16_t(entry));
    if (kind == Kind::Create) {   // what the Finish button does (5E70A0)
        rdram[Room + RoomStep] = 3;
        rdram[Room + RoomSub] = 0;
    } else {                      // what Enter Room does (5E7FF0)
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
    o3_005E70A0_0x5e70a0(rdram, ctx, runtime);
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
    o3_005E7700_0x5e7700(rdram, ctx, runtime);
    if (!featureReady() || uint8_t(GPR_U32(ctx, 2)) != FieldCharacter) return;
    SET_GPR_U32(ctx, 2, previous < FieldCharacter ? FieldFinish : FieldCharacter - 1);
}
// Enter room (step 1): only the Enter Room field.
void enterRoom(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind == Kind::Enter) { update(rdram, ctx, runtime); returnToCaller(ctx); return; }
    if (!featureReady()) { o3_005E7FF0_0x5e7ff0(rdram, ctx, runtime); return; }
    const uint8_t step = room8(rdram, RoomStep), sub = room8(rdram, RoomSub), view = room8(rdram, RoomView);
    if (sub == 1) rdram[Room + RoomEnterField] = 1;
    o3_005E7FF0_0x5e7ff0(rdram, ctx, runtime);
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
    o3_005EA9A0_0x5ea9a0(rdram, ctx, runtime);
    drawingRoom = false;
}
void enterText(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    drawingRoom = featureReady();
    o3_005EB6C0_0x5eb6c0(rdram, ctx, runtime);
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
    o3_0060B260_0x60b260(rdram, ctx, runtime);
}
void fieldFrame(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t record = GPR_U32(ctx, 4);
    o3_005EB0C0_0x5eb0c0(rdram, ctx, runtime);
    if (featureReady() && inRam(record, 4) && rdram[record + 2] == 1) rdram[record + 1] = 0;   // character icon
}
// Network front end, once per update: a selection whose room screen stopped running
// (the flow moved on, e.g. a lost connection) is closed.
void frontEnd(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    session.handled = false;
    o3_00608820_0x608820(rdram, ctx, runtime);
    if (session.kind == Kind::None || session.handled || ++session.missed < 30) return;
    const R5900Context after = *ctx;
    std::fprintf(stderr, "[CHAR-SELECT] closed: the room screen is gone\n");
    finish(rdram, ctx, runtime, false);
    *ctx = after;
}

// The lobby's backgrounds are not drawn over an open selection:
// - the blue smoke: two full-screen records (649FA0, 649FF4, set up by 58EAA0) that the
//   record draw 58EC50 scrolls and draws through 58F250 while 6E3317 is set, which the
//   record clear 58EB20 does (so opening the selection turns it on);
// - the network module's scrolling layers (615570, from its draw 6156C0 while +15C is set).
void lobbySmoke(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind != Kind::None) { returnToCaller(ctx); return; }
    o3_0058F250_0x58f250(rdram, ctx, runtime);
}
void lobbyLayers(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    if (session.kind != Kind::None) { returnToCaller(ctx); return; }
    o3_00615570_0x615570(rdram, ctx, runtime);
}
// Single player: the selection's draw callback 59EC30 (states 9, 10 and 15) gets the stats
// panel too. An online selection draws it after its own update.
void selectionDraw(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    o1_0059EC30_0x59ec30(rdram, ctx, runtime);
    if (session.kind != Kind::None) return;
    const uint32_t ws = get32(rdram, WorkspaceGlobal);
    if (!inRam(ws, WorkspaceBytes)) return;
    const uint32_t param = get32(rdram, ws + 4);
    if (!inRam(param, 0x10)) return;
    drawStats(rdram, ctx, runtime, ws, param);
}

// The scenario's NPC mask, 597EB0(scenario) = *(6E37C0) + 484 * scenario + 4 (16 bytes, one
// bit per NPC table row), read only by the room entry builder 5EBFA0. File #2 rooms take any
// unlocked NPC, in every scenario, so the mask reads as all set: 16 bytes in the network
// overlay's code bytes (never read by the recompiled code), rewritten on every call.
constexpr uint32_t AnyNpcMask = Scratch + 0x100;
void scenarioNpcMask(uint8_t* rdram, R5900Context* ctx, PS2Runtime*) {
    std::memset(rdram + AnyNpcMask, 0xFF, 16);
    SET_GPR_U32(ctx, 2, AnyNpcMask);
    returnToCaller(ctx);
}

// The selection's NPC list builder 59C590(workspace): an online selection keeps only the
// NPCs its room offers (limitNpcs).
void npcLists(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t ws = GPR_U32(ctx, 4);
    o1_0059C590_0x59c590(rdram, ctx, runtime);
    if (session.kind != Kind::None && ws == session.workspace) limitNpcs(rdram, ws);
}

// Overlay loader 134BC0(dat index): keep the single-player overlay's image, and mark
// the network overlay's room panel (piece 11 ends the chain) when it is loaded.
void loadOverlay(uint8_t* rdram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t before = get32(rdram, OverlayBase + 4);
    sub_00134BC0_0x134bc0(rdram, ctx, runtime);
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
    static_assert(ImageEnd <= SelectArea && SelectAreaEnd <= Scratch && AnyNpcMask + 16 <= NetworkCodeEnd &&
                  BoxRecord >= 0x5AE950 && PanelTextEnd <= 0x5AF430,
                  "image, selection area and scratch inside the network code bytes, apart");
    runtime.registerFunction(0x134BC0u, loadOverlay);
    runtime.registerFunction(0x1E0600u, textureState);
    runtime.registerFunction(0x13B080u, addCallback);
    runtime.registerFunction(0x13B0F0u, removeCallback);
    auto room = [&runtime](uint32_t address, PS2Runtime::RecompiledFunction fn) {
        runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, NetworkOverlay, address, fn);
    };
    room(0x5E70A0u, ruleFields);
    room(0x5E7700u, ruleNextField);
    room(0x5E7FF0u, enterRoom);
    room(0x5EA9A0u, ruleText);
    room(0x5EB6C0u, enterText);
    room(0x60B260u, drawText);
    room(0x5EB0C0u, fieldFrame);
    room(0x608820u, frontEnd);
    room(0x58F250u, lobbySmoke);
    room(0x615570u, lobbyLayers);
    room(0x597EB0u, scenarioNpcMask);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, SelectOverlay, 0x59EC30u, selectionDraw);
    runtime.registerOverlayFunction(OverlayBase, OverlayMagic, 4u, SelectOverlay, 0x59C590u, npcLists);
}
} // namespace reo_online_character_select
