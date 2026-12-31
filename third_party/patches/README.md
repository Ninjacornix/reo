# Dependency patches

Patch `0144` lets REO implement the mouse look functions of `0132` on Linux. The
stubs used outside Windows and macOS become weak, so
`runtime/input/linux_input.cpp` can replace them; other runtime consumers still
link. Windows and macOS are unchanged. The complete 143-patch series reapplies at
the recorded pin. A rebuilt runtime is required.

Patch `0143` gives the other VU0 control registers their hardware numbers: 16 STATUS,
17 MAC, 18 CLIP, 20 R, 21 I, 22 Q, 26 TPC, 28 FBRST, 29 VPU_STAT and 31 CMSAR1. CFC2
selectors 0-15 read the integer registers, as CTC2 already wrote them. The games' light
setup writes its colour scale to I with CTC2, but the recompiler stored it in another
field, so `VMULI` and `VMINII` used 0 and every light colour became black. MAC, TPC and
VPU_STAT are read-only, and writing CMSAR1 stores the address without starting VU1. The
complete 142-patch series reapplies at the recorded pin. A regenerated and rebuilt game
is required.

Patch `0142` maps VU0 control register 27 to CMSAR0, the `VCALLMSR` start address.
The recompiler had it as XITOP, and `VCALLMSR` read it from `ctx->vi[27]`, past the
16 integer registers. CTC2 and `VCALLMSR` now share `vu0_cmsar0`, CFC2 selector 7
reads VI7, and integer register fields use their low four bits, as the hardware has
16 registers. The complete 141-patch series reapplies at the recorded pin. A
regenerated and rebuilt game is required.

Patch `0141` makes the Linux game window follow the launcher's display settings,
as `0112` and `0117` do on macOS. The window opens at `REO_WINDOW_WIDTH` x
`REO_WINDOW_HEIGHT`, and `REO_FULLSCREEN=1` asks the window manager for fullscreen
in the monitor's current video mode, so the desktop resolution does not change.
Windows and macOS are unchanged. The complete 140-patch series reapplies at the
recorded pin. A rebuilt runtime is required.

Patch `0140` presents the Linux resident GPU path into an X11 child window, as
`0106` does on Windows. raylib's OpenGL surface already owns the GLFW window, and
on native X11 the NVIDIA driver then refuses a Vulkan swapchain on it
(`VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`). The child follows the window size and
selects no events, so mouse and keyboard input stay with the GLFW window. Windows
and macOS are unchanged. The complete 139-patch series reapplies at the recorded
pin. A rebuilt runtime is required.

Patch `0139` lets REO read Linux input on the window thread. The Linux
`ps2PresentationWindow` runs every frame on the thread that owns the GLFW
window, so it calls REO's `reoLinuxInputCapture` there before converting the
handle; the pad worker reads only the copied snapshot. The hook is weak, so
other runtime consumers still link. Windows and macOS are unchanged. The
complete 138-patch series reapplies at the recorded pin. A rebuilt runtime is
required.

Patch `0138` gives the Linux resident GPU presenter the X11 window. On Linux,
raylib's `GetWindowHandle()` returns the `GLFWwindow` pointer rather than a
native handle, so `ps2PresentationWindow` converts it with `glfwGetX11Window`
before it is published as the presentation target. Windows and macOS are
unchanged. The complete 137-patch series reapplies at the recorded pin. A
rebuilt runtime is required.

Patch `0134` makes VU0 macro-mode float results saturate like the PS2 (issue #127).
VMUL/VADD/VSUB/VMADD (and their ACC, broadcast, Q and I forms through the shared
`PS2_V*` macros), OPMUL, vector VDIV, and the Q results of VSQRT/VRSQRT/VDIV turn
any non-finite lane into sign|0x7F7FFFFF instead of inf/NaN. File #1's collision
walk 0x579730 is given a far point x = 2^127; with inf its direction became
(0,0,0) and the walk overran its 256-word stack buffer across guest RAM. The
complete 135-patch series reapplies at the recorded pin. A regenerated and
rebuilt game is required.

Patch `0130` adds an explicit versioned muted RNA metadata refresh for the
native-source adapter. It retains exact runtime sound-control admission and
actual unsorted RNA traversal, validates every row before requesting voice
configuration, and never queues original PCM or changes playback clocks. The
complete 131-patch series reapplies at the recorded pin. A matching rebuilt
runtime is required. See [the handoff and qualification limits](../../docs/native-media/MUTED_RNA_METADATA.md).

Patch `0128` admits the measured sound state RPC `0x10` and reproduces the
existing generic reply through owned RAM transport, including alias and clamp
rules. Existing query routes and ABI layouts are unchanged. The full 129-patch
series, frozen reply comparisons and both compilers' affected objects pass;
matching linked game retest remains required. See the
[reply qualification](../../docs/native-media/SOUND_RPC10_COMPATIBILITY.md).

Patch `0127` adds bounded native sound RPC refusal identity logs. It preserves
existing request coverage, guest access, completion and published ABI layouts.
The complete 128-patch series and both compilers' affected objects/capture
checks pass; a matching rebuilt runtime is required. See the
[diagnostic evidence](../../docs/native-media/SOUND_RPC_DIAGNOSTIC_IDENTITY.md).

These patches change dependency checkouts; they are stored here so the dependency source and local changes remain reproducible and reviewable.

## PS2Recomp

`tools/setup_deps.ps1` checks out its pinned PS2Recomp commit under `third_party/PS2Recomp`, then applies `ps2recomp/*.patch` in filename order. It checks whether each patch is already applied before applying it again. The patched dependency builds the runtime library used by the game.

The submodule records the upstream base, not the uncommitted patched state. Every required local change must therefore be represented in the patch series. A modified dependency checkout alone is not a reproducible public contribution.

The current series contains patches `0001` through `0099`. Patch `0092` applies
without depending on an unpublished instrumentation include. Patch `0093`
collects the authored host/runtime integration, async VIF1 worker, window
shortcuts and thread-termination wake fix. Its predecessor focused patches are
preserved under `ps2recomp-history/` for review and are not applied twice.
The complete current series has been checked against a fresh pinned worktree.
Patch `0094` makes an explicit function-map range replace a discovered range at
the same address, preventing local regeneration from extending into later data.
Patch `0095` makes integer types and optional stack diagnostics portable to Linux.
Patch `0096` speeds up source instrumentation (see the v1.0.11 notes). Patch `0097` clears
the pending movie DMA publication explicitly when the final tag takes it over: a moved-from
`std::function` is not guaranteed empty, and with libc++ (the llvm-mingw release toolchain) a
leftover copy stopped every release-built game at its first GPU movie.

Patches `0098` and `0099` remove source-guard overhead that slowed the whole game while no
source owner is bound, which is always the case in release builds. Profiling showed the
original CPU movie decoder (needed on GPUs without a hardware MPEG-2 decoder, such as AMD
RDNA 4) at 4-5 frames per second against the stream's 29.97, and gameplay advancing about
9 game updates per second instead of 30. With both patches and the matching inline paths in
`tools/parallel_gs_backend/resident_geometry/guarded_source_overlay.hpp`, a Ryzen 5 2600
plays movies at 27-31 fps (23-25 in the heaviest scene) and gameplay at 29.6 updates/s:

- `0098` (runtime): generated register/context accessors take an inline plain copy while no
  owner is bound, which is when the guarded lookup finds no target and does exactly that
  copy; resident-wait switches are read from the environment once instead of on every
  memory-mapped register write; and `refuseUnguardedSource` stops the game if code emitted
  without guards runs while an owner is bound.
- `0099` (generator): `PS2RECOMP_UNGUARDED_RANGES` names guest address ranges emitted
  without source instrumentation. `tools/local_build/generate_game.py` passes the game's
  libmpeg decoder, 0x142000-0x147FFF, to the main and extra passes (95 functions). No source
  owner reads it, and owners are only bound by the resident GPU geometry path, which release
  launchers leave off. Those bodies are wrapped in the new `ps2_plain_access_begin.hpp` /
  `ps2_plain_access_end.hpp` (generated from `ps2_runtime_macros.h`): a compile batch shares a
  translation unit, and an earlier instrumented file would otherwise leave the guarded
  register/memory accessor macros in effect.

Locally generated game bodies, including instrumented original IRQ functions,
remain excluded. Applying the runtime patches is not a substitute for generating
game code from the user's supported disc. Experimental graphics source builds
still require their matching local generated bodies and graphics dependencies;
see [the build guide](../../docs/BUILDING.md).

When updating the dependency:

1. Start with a separate checkout at the recorded base; keep active build checkouts intact.
2. Apply the existing series and verify the result.
3. Export the new focused dependency change as the next numbered patch.
4. Apply the entire series to another clean checkout and run the affected checks.

Keep the dependency's license and attribution. Do not run checkout/reset over somebody else's modified submodule to test a series.

Patch 0096 optimizes source-guard matching without changing its patterns or
refusal rules. It must be compiled into the independent recompiler used in a
new kit; changing the separate root header does not update an old tool binary.
The import benchmark compares all generated guest files and ordered registration
results against the pre-patch tool; see [the report](../../docs/IMPORT_PROFILE.md).

## paraLLEl-GS

`parallel-gs/` contains graphics dependency patches. The ordinary setup script does **not** apply this series or build its full GPU dependency graph. A GPU build must use the matching source revision, libraries and patch series. Do not assume that the PS2Recomp setup also configures paraLLEl-GS.

Some current GPU integration paths remain local experiments; see [the build guide](../../docs/BUILDING.md). Changes still present only in a local dependency tree need a reproducible patch before release.

The runtime witness catalogues contain addresses only in published metadata.
After extracting your own supported ELF, generate their instruction words locally:

```powershell
python tools/local_build/generate_catalogues.py --elf game_data/SLUS_207.65 --manifest recomp/config/local_source_catalogues.json --output third_party/PS2Recomp/ps2xRuntime/src/lib/local_source_catalogues
```

Do this after applying the runtime patch series and before compiling affected
runtime sources. These generated `.inc` files must remain local.

Patch 0100 adds optional 64 MB native memory backing for enemy assets while retaining the original 32 MB console heap, stack and reported RAM size. CPU memory helpers, disc reads and DMA paths use the configured backing size. The default remains 32 MB. The Randomizer requests the additional bank before guest execution.

Patch `0124` extends the existing opt-in PCM backend registry with a complete V2
PCM/bank owner, whole-call sound RPC/control admission and runtime/RAM-qualified
status transfers. Existing V1 PCM registration and ordinary legacy behavior remain
available; no backend is installed by default. Its focused diff is reproduced from
the qualified124 source and the entire125-patch series is checked in a fresh
pinned checkout. GCC and bundled LLVM isolated tests retain original PCM/bank
observations and compile all five affected production objects against matching
headers. See [the implementation and qualification report](../../docs/native-media/AUDIO_BANK_BACKEND_DISPATCH.md)
for the exact source/receipt identities, terminal cancellation policy and remaining
aggregate/capture/device validation. A matching rebuilt dependency is required;
adding the header to an old sealed runtime library does not supply V2.

Patch `0125` adds a separate optional native-sound RAM capture companion while
preserving published V1/V2 layouts. Its new install transaction holds the actual
pre-run lease through publication; selected sound RPC/status paths use explicit
accepted-call read/control/forward-copy capabilities and bounded owned packet
loans. No default reader or production factory is installed. The full126-patch
series reapplies from the recorded pin, and both compiler suites compile matching
production objects. The [qualification report](../../docs/native-media/NATIVE_SOUND_RAM_CAPTURE_DISPATCH.md)
records exact inputs, refusal limits and reviewed completion-order corrections.
Use a coherent rebuilt runtime and matching headers before enabling it.

Patch `0126` adds a retained selected-backend profile for sound capture, with
actual pre-run/GS-owner admission and control exclusion across renderer and RAM
reinitialization. It preserves the concrete backend type and ordinary rendering.
The full127-patch series reapplies; matching source objects, concurrency controls
and prior audio observations pass on GCC and bundled LLVM. The
[profile qualification](../../docs/native-media/GS_SOUND_RAM_PROFILE.md) records
the exact cohort and remaining RAM/factory/device obligations. This capability
does not itself authorize memory copies or install a native audio backend.
