# Scenario runtime investigation: issue #26

[Issue #26](https://github.com/Ninjacornix/reo/issues/26) reports two symptoms in
v1.0.20-rc0: slow motion in Below Freezing Point and a crash on Hellfire's building
ledge. They require separate validation. Investigation started on Windows x64
from `develop` commit `9d9e089`, in an isolated worktree, on 2026-10-29.

## Hellfire: missing actor callback

The reporter's crash log ends with an unimplemented call to `0x005D8620`, with
return address `0x00573864`. The latter is the return site of the actor callback
dispatch in `0x00573840`. Repeated missing-function warnings precede the crash.

The supported File #1 NTSC-U v2.00 ELF is SHA-256
`06bd5fd7243144cd30cdd0c0023763a369738cb91b177b35e85f6a4782b4ca46`.
The locally extracted `BIN/2.DAT` image has load base `0x00570000`, overlay ID 3
and decompressed SHA-256
`45360a971e88878312576abaebd1a7b8346f7e94cc032adde9172343f14e6226`.

Instruction inspection establishes three callable entries inside one old map row:

| Entry | Exclusive end | Behavior |
| --- | --- | --- |
| `0x005D85E0` | `0x005D861C` | Checks a related actor, may change state, then tail-calls the shared body |
| `0x005D8620` | `0x005D8628` | Tail-calls the shared body without running the preceding checks |
| `0x005D8630` | `0x005D8850` | Executes the shared state handler and restores its own stack frame |

`recomp/config/overlay_maps/ovl2.csv` now describes these separately. This makes
both overlay generators emit distinct functions and ID-gated registrations.
Registering `0x005D8620` as an alias of the old generated function would execute
the wrong prelude, because that function does not resume at this entry.

## Validation

- PASS: `python -m unittest discover -s tools/local_build -p test_overlay_entries.py -v`
  with `REO_TEST_RECOMPILER` set to the existing patched tool: four tests. The
  synthetic integration fixture checks registration, exact bounds and tail-call
  separation without using game data. The map test fails against the old row.
- PASS: `python -m unittest discover -s tools/file2_port -p test_scan_overlay_gaps.py -v`:
  eight scanner tests.
- PASS: `python tools/overlay_recomp.py <private-overlay-directory> <patched-recompiler>
  --maps recomp/config/overlay_maps 2` against the locally extracted owned overlay.
  The generated registry includes all three entries; the shared body's generated
  resume entries remain registered.
- PASS: a private MSVC fixture compiled the three regenerated functions and
  dispatched them through the existing runtime's overlay lookup. Nine checks
  cover callback lookup, original return PC/stack restoration, skipping the
  unrelated prelude, retaining that prelude's state transition, and rejecting
  a different loaded overlay ID. Two downstream cleanup functions were test
  doubles; this was not a full actor or scenario simulation.

The complete Hellfire ledge route still needs a gameplay retest. Existing builds
must regenerate and recompile the overlay; editing the map does not patch an
already-built RC0 executable. Generated sources and owned assets remain local.

### Common helper reached during the opening retest

The Hellfire opening then exposed repeated missing-function warnings at
`0x00370080`. This is the first code entry in the common `BIN/0.DAT` overlay
(load base `0x00370000`, overlay ID 1), immediately after its 0x80-byte header.
The old `ovl0.csv` started its real code map at `0x003700C0`, omitting this entry.

Instruction inspection shows a complete 64-byte function at
`0x00370080..0x003700C0`: mask the input to eight bits, convert to float, multiply
by the original scale at `0x0038B298`, and tail-call `0x00192190`. The adjacent
`0x003700C0` entry handles a different input width, so it is not an alias.

`ovl0.csv` now includes the missing range. The synthetic overlay regression checks
that the first code entry is registered with the correct loaded-overlay identity
while header rows remain excluded. A private native fixture also executes the
actual regenerated helper for all 256 eight-bit inputs and three wider inputs,
checking the float argument, original return address, unchanged stack and rejection
under a different overlay ID. The downstream math target is a test double in this
fixture; the opening retest exercises the real target. The final Hellfire retest
removed all 710 missing-helper warnings seen in the preceding run.

## Below Freezing Point: missing compiled VU variants

The reporter's second log shows 60 VBlanks/presentations per second but only
15 original game updates per second near its end. Main-thread samples concentrate
at `0x0018D678`, reached from `0x0019F6C0` with return address `0x0019F6D8`.

This is the game's frame queue busy-count loop, waiting on
`0x0029F704 + 4 * (1 - RAM[0x0029FDB4])`. The original VIF1 DMA callback
`0x0018D160` decrements that count at `0x0018D224` after checking completion.
The log has matching raised/handled VIF1 interrupt counts. Its aggregate worker
processing time alone does not distinguish expensive room-specific VU work from
delayed completion delivery.

An isolated local run reproduced the slowdown in the subway starting room on a
Ryzen 5 2600 / RX 570. The route used Kevin, Normal difficulty, default partners,
native internal resolution, 640 x 480 output and no post AA. Only scenario unlocks
were enabled, with copied saves; health, ammunition and gameplay timing stayed
unchanged. The owned ISO was mounted read-only for the test.

VIF timing and actual program collection identified three uncatalogued VU images.
The dominant image used the interpreter for every instruction and accounted for
77.9% of VU time in the diagnostic window. VIF batches spent about 60 ms executing
VU programs while measured GS queue waits were only tens of microseconds.
Each new image was independently reconstructed byte-for-byte from ordered uploads
and file offsets in the supported ELF:

| SHA-256 prefix | Observed entry PCs (bytes) |
| --- | --- |
| `85e7a8fbc584` | 0, 128, 536, 1720 |
| `c5e55542acbe` | 0, 128, 544, 1600, 2944 |
| `e6181d374c50` | 0, 120, 320, 1048 |

`local_vu_images.json` now includes these exact identities, copy ranges and entry
keys. The local generator emits a separate default table for marked images and
entry keys. Runtime registration uses that table automatically; `REO_VU_WHOLE=0`
disables it and `REO_VU_WHOLE=1` admits the full experimental table. Older metadata,
raw diagnostic captures and older generated factories retain their opt-in behavior.
The existing specialized/native routes continue to take precedence.

Validation:

- PASS: all 11 catalogued images reconstruct to their expected SHA-256, including
  exact byte equality with all four launched images from the captured route.
- PASS: seven synthetic default-policy tests and eight existing local-generation
  tests. Mixed raw captures cannot broaden the entry keys admitted by default.
- PASS: twelve native registration checks exercise default admission, explicit
  opt-in/out, the master switch, and backward compatibility with an older factory.
- PASS: the reusable `tools/vu_whole_aot/run-check.bat` oracle replays 512 captured
  `c5e55542acbe` invocations plus 64 each for `85e7a8fbc584` and `e6181d374c50`,
  covering every observed entry of all three variants. Compiled execution matches
  the interpreter for every byte of the 632-byte VU state, 16 KiB VU data and
  604 GIF packets (1,085,440 bytes).
- PASS: the final default build restores normal game updates and clock advancement
  without any `REO_VU_WHOLE` override. Startup confirms exactly three default
  programs registered; both runs exit normally with no dropped or invalid clock
  observations.

| Measurement, room seconds 3 through 13 | Baseline | Final default build |
| --- | ---: | ---: |
| Game updates/s | 14.975 | 29.993 |
| Game clock units/s | 29.949 | 59.987 |
| Median update interval | 66.634 ms | 33.282 ms |
| p99 update interval | 68.209 ms | 35.657 ms |

The timing comparison uses selected-player, unpaused phase-2 updates with identical
settings and warmed shaders. VU census, program collection and kick profiling were
disabled for timing: census hashing itself slows this workload. Presentation stayed
at 60 Hz in both builds. The candidate replaces the generated VU table and its
registration hook; the preceding eight-image factory matches the current
generator's old-plan output. Full scenario completion and other frozen areas
remain untested. Test processes were closed and the task-mounted ISO dismounted;
original saves and the separate dirty checkout were preserved.

## All five chapter openings

At the owner's request, the opening of every File #1 chapter was checked with
`builtin unlock` and a fresh private copy of the saves for each run. Kevin, Normal
difficulty, default partners and the same native-resolution graphics settings
were used. The driver selected each chapter through ordinary controller input,
confirmed its actual menu cursor and captured the opening visually. Boot-only
fast-forward ended before the menu; gameplay and the measured window ran at
normal speed.

Each opening ran for 25 seconds, with a 28-second Below Freezing Point follow-up
to check movement before its next cutscene. Update rates use unpaused selected
player observations in opening seconds 3 through 13. Movement required position
changes during ordinary pad input while staying in the same room and unpaused
gameplay, rather than counting a cutscene relocation.

| Chapter | Initial gameplay room | Updates/s | Movement | Crash / missing functions |
| --- | ---: | ---: | --- | --- |
| Outbreak | 1 | 29.998 | Verified | None |
| Below Freezing Point | 1 | 29.999 | Verified | None |
| The Hive | 8 | 29.998 | Verified | None |
| Hellfire | 27 | 29.998 | Verified | None |
| Decisions, Decisions | 80 | 30.002 | Verified | None |

All accepted runs exited normally with game-clock advancement near 60 units/s.
Two logs contain `PS2 Thread Exit` cancellation messages only after the test
requested window closure; these are retained separately from gameplay errors.
The first Hellfire run exposed the common helper gap described above. Hellfire
and Below Freezing Point were repeated after adding that entry; the other three
runs already had both original issue fixes and never called the missing helper.

Private evidence is under `build-ninja/issue26/chapter-opening/summary.json`, with
per-chapter screenshots, input histories, launch identities and clock recordings.
The final helper build is SHA-256
`73bd0ee8dc4e750e29e1c70101a11d031e123769bb78190edb25d7901e2cfef8`;
the preceding build differs only by the added common-helper function and
registration. No test processes remain and the task-mounted ISO was detached.
Original saves were preserved. These checks cover beginnings, not full chapters
or the Hellfire ledge traversal.

## RC1 follow-up: ice and smoke effects (issue #26)

The [latest report on 2026-10-31](https://github.com/Ninjacornix/reo/issues/26#issuecomment-6547642583)
confirms that RC1 fixes the Hellfire crash, but reports slow motion in Below
Freezing Point's frozen areas and Hellfire's smoke areas. It does not include a
new RC1 log, exact room names, or a save at the slow room. The earlier tables
above cover chapter openings only. They do not establish that this remaining
report is fixed, nor that GPU utilization is its cause.

Branch `fix/issue-26-rc1-effects-performance` adds a File #1 diagnostic chapter
selector to the existing automatic input route:

```
REO_TEST_ROUTE=gameplay
REO_TEST_SCENARIO=1
```

Chapter indices are 0 Outbreak, 1 Below Freezing Point, 2 The Hive, 3 Hellfire,
and 4 Decisions, Decisions. Use a private memory-card directory and unlock all
five chapters there; a temporary `REO-CHEATS-2` manifest with `builtin unlock`
can provide availability. The route observes the original list count and
cursor and sends ordinary pad input. It also confirms the extra unlocked-mode
screen before difficulty selection, retaining the default choice. Missing or
empty `REO_TEST_SCENARIO` retains the existing route. Invalid arguments,
explicit File #2 selection and incomplete lists stop automatic input. No guest
state is patched by the selector. Fixture instructions are in
`tools/scenario_route_check/README.md`.

For reproduction, retain `runtime.log`, a game-clock journal, chapter/room and
player movement details. Record an ordinary warmed run with VU collection and
profiling disabled before collecting a separate diagnostic pass. The existing
`REO_VU_PROGRAM_LOG=1` / `REO_VU_PROGRAM_DIR` observer can identify uploaded and
launched images, but its full-image hashing and disk writes perturb timing.
A collector limit can stop observation before the affected room; check its
termination record. Compare actual launched image/entry identities against
`recomp/config/local_vu_images.json`; matching the catalogue alone does not prove
that an optimized executor ran or that its output is correct.

The default remains the three previously verified VU images. Do not treat
`REO_VU_WHOLE=1` as a released fix: the additional experimental images require
replay and visible-room verification. Also, the current whole-program branch
of the dependency reports zero matched pairs to kick/cost attribution despite
updating its census count. Its generic/unknown pair totals cannot, on their
own, establish interpreter fallback; inspect actual admission or replay first.

Local follow-up uses the Mac native build as an offscreen diagnostic rig.
It cannot establish Windows RTX 3060 utilization, visible effects correctness,
or MoltenVK/native-Metal performance equivalence. RC1 slow-room verification
remains open pending a precise reproduction and a visible Windows run.

Follow-up checks on Apple M2 / MoltenVK, native resolution, offscreen:

- The C++ fixture passes 68 checks; the native File #1 bridge compiles and links.
- Below Freezing Point selects cursor 1 of 5, confirms the unlocked-mode screen
  and reaches room 1. The journal contains 1,353 actor observations, 450 ordinary
  updates over 15.00085 host seconds (29.998 updates/s), with zero dropped,
  invalid or unpublished records. This is an instrumented diagnostic window,
  not a benchmark of the reporter's slow room.
- Hellfire selects cursor 3 of 5 and passes the same menu confirmations. The
  80-second run exits normally but produces zero active-actor journal rows.
  The route's early `reached gameplay` message alone is insufficient evidence
  of interactive gameplay; this run does not validate Hellfire performance.
- Both VU collectors stop at their 64 MiB byte limit: 339,745 launches for
  Below Freezing Point and 341,471 for Hellfire. No unknown image appears in
  the collected portion. Later execution is unobserved. The Below Freezing
  Point portion includes all three already-approved default images, so simply
  adding those images again would not address this report.

Private evidence is under `build-ninja/issue26/chapter-1-confirmed`,
`chapter-3-confirmed` and `follow-up-summary.json`. The local candidate reuses
Mac build objects, replacing only `pad2TestRoute` plus its new header. It is
not a rebuilt or tested Windows RC1 executable. Raw VU images, game data,
private cards and binaries remain ignored and are not part of this branch.

## Second RC1 follow-up: music across transitions

The [second follow-up](https://github.com/Ninjacornix/reo/issues/26#issuecomment-6549086698)
reports completing Decisions, Decisions without other issues, but hearing ambient
music through loading screens, cutscenes and FMVs. Together, the last two
comments leave two separate reports: effects slowdown and audio across
transitions. Neither comment contains a new RC1 log or a precise reproduction.

Branch `fix/issue-26-music-transitions` carries the earlier chapter diagnostics
and fixes a confirmed audio lifecycle defect with dependency patch
`0113-cri-release-destroyed-rna-voices.patch`. Previously, `PS2RNA_DESTROY` erased
the RPC metadata but left the independent host mixer voice playing. That voice
could continue consuming queued PCM, survive a pending drain, and play again if
its former ring received more data. The host now removes that one voice under
the existing mixer mutex before erasing its RPC metadata. Other voices and
shared channel queues retain their ownership and playback. Ordinary STOP,
pause, and natural-end draining are unchanged; globally discarding all stopped
PCM would risk clipping speech endings.

`tools/audio_transition_check` drives real DTX RPC and RNA control DMA, supplies
synthetic signed PCM at the producer boundary, and inspects real mixer output.
The baseline fails after 15 checks at `Destroy silences only the destroyed host
voice`. The patched sources pass all 30 checks, covering continued speech,
repeated destruction, old-ring refill, accepted speech tails and destruction
during a pending drain. The existing owned File #1 mixer/bank regression also
passes 465 checks. The new patch applies to the canonical SDK after the existing
release patches; the original SDK checkout and game executable remain intact.
See the fixture README for the reproducible Mac Ninja runner and source-hash
receipts. No Windows executable has been validated by these checks.

A 130-second offscreen Hellfire baseline records the menu BGM stop, subsequent
FMV audio and entry into room 27. Its journal has 1,144 actor observations but no
eligible continuous gameplay segment, so it supplies no accepted performance
measurement. The trace includes no `PS2RNA_DESTROY` call: it does not establish
that the lifecycle defect explains the reporter's entire ambient-music case.
The native candidate also exits normally after 130 seconds with zero active
threads, 1,082 actor observations and zero dropped/invalid/unpublished records.
It likewise has no eligible gameplay segment and does not exercise RNA
destruction during this opening. Its provenance and log are retained in
`audio-candidate` and `chapter-3-candidate` under the evidence directory. Visible
Windows testing of the reported loading/cutscene/FMV sequence is still required.
Ice and smoke performance remains unresolved by this audio change.

Private evidence stays under `build-ninja/issue26-audio`: `repro-baseline`,
`repro-candidate`, `mixer-regression.log`, and `chapter-3-confirmed`. The audio
fixture uses synthetic samples; owned game assets, session logs, cards and
native binaries remain ignored.

### Windows follow-up: cancelled sequences and interrupted streams

The Windows follow-up found two additional defects beyond RNA destruction.
Bank cancellation released the currently playing notes without retiring their
TQ sequence. A repeating ambient sequence could therefore schedule new notes
after cancellation. Patch 0114 retires the scheduler on explicit or flagged
replacement cancellation while preserving the release envelope and unrelated
sequences. An ordinary AllNotesOff within a sequence still retains its scheduler.
The new `bank_cancel.cpp` fixture uses authored repeating TQ commands with the
owned menu bank: the old helper fails at check 16, and the patched helper passes
35 checks, including targeted/repeated cancellation and replacement. Original-driver
inspection also confirms that cancellation masks both selectors to seven bits;
their high bits do not request wildcard cancellation.

This inspection uses the existing Ghidra `reoiso` project. The original
`/iop/10_mod10.irx` `Tsnd_tqcancel` entry is `0x2ED0`: its first instructions mask
both selectors with `0x7F`, and it sets the matching request's cancel bit. The
sequence worker `tsnd_tq` at `0x3358` processes that bit and clears the active
request on the ordinary cancel path. Original instruction bytes corroborate the
selector masks; the project's imperfect function-return annotations do not
establish complete decompiler control-flow coverage.

The RPC stop helper also always drained PCM, despite its documented distinction
between natural endings and intentional cuts. A Windows Below Freezing Point
opening records a stereo music stop with four unreturned chunks (32,768 bytes)
and 18,144 queued samples on each channel. Patch 0115 discards a stopped stream's
PCM when its producer still owns outstanding chunks and cancels any pending
drain. An acknowledged natural ending still plays its accepted tail. The extended
RPC fixture transfers PCM through real SJX and RNA mailboxes: with patch 0113
alone it fails at check 37; with patch 0115 it passes all 46 checks. These tests
use synthetic PCM and the production runtime/RPC/mixer, without an audio device.

The existing owned-data mixer regressions pass 465 File #1 checks and 330 File #2
checks with the bank cancellation change. The independent source SDK and its
uncommitted working edits remain untouched; fixtures stage sealed RC1 inputs.
Local Windows evidence is retained under `build-ninja/issue26-verify` and
`build-ninja/issue26-bank-*`. The room and silent transition follow-ups below
extend this acceptance work.

### Windows ice/smoke VU coverage

The Windows room investigation reproduced a CPU-side VU bottleneck in Hellfire's
boiler room (scenario 2, room 28). A clean baseline at 4x internal resolution and
SMAA averaged 18.0 game updates/second; the candidate averaged 29.9 at the same
player position. Median large VIF batches fell from 49.6 ms to 25.1 ms. Display
presentation remained near 60 Hz in both cases, so presentation FPS alone hid
the simulation slowdown. These are local measurements with concurrent desktop
work, not a hardware-independent performance guarantee.

Two existing File #1 VU images used in the frozen lab were still opt-in:
`2ea02b...` and `5273fa...`. The boiler room also uploads an uncatalogued complete
image, `c41dc6...`, whose active instructions differ from the superficially
similar `2ea02b...` image. The catalogue now reconstructs that exact 16 KiB image
from four ranges of the owned, hash-checked ELF. These three images are admitted
by default only through their recorded entry points. The other six experimental
images retain their opt-in policy. Full-image comparison, capture exclusion and
unknown-program fallback remain in force; no effect or geometry is removed.

The final six-program default table passes 1,185 captured-input replays against
the production interpreter: 173 frozen-lab inputs for `2ea02b...`, 64 frozen and
64 Hellfire inputs for `5273fa...`, 244 boiler-room inputs for `c41dc6...`, and
640 regression inputs covering the three previous default images. Each replay
compares the complete 632-byte VU state, 16 KiB data bank and both emitted GIF
packet streams. The newly admitted programs' isolated replays are approximately
four to five times faster. The check tool's `--default` mode requires every
capture to select the actual default table, rather than the experimental table.
The owned-data audio checks still pass 46 RPC/PCM checks, 35 bank-cancellation
checks, 465 File #1 mixer checks and 330 File #2 mixer checks.

The low-temperature lab (scenario 35, room 28) retains 30 updates/second at 4x
and SMAA on this host. Its VU work is reduced, but this host did not reproduce a
sub-30 rate in that particular frozen-room view. Room fixtures enter through
the original room-request/cleanup/loading path with an existing arrival point;
they do not constitute complete chapter playthroughs. Separate ordinary-pad
traversal reaches the tunnel, platform and lift passage. Test windows stay
hidden and no audio device is initialized. A private PCM sink can advance the
production stream and bank mixers without sending sound to the desktop.

Evidence stays in the ignored `build-ninja/issue26-verify` directory:
`hellfire-background-06` is the clean baseline, `hellfire-background-05` the
boiler candidate, and `bfp-background-10` the final frozen-room candidate.
`vu-oracle-default-04` contains the final default-table output comparisons;
the comparison JSON files record the timing scope. Captures, translated game
instructions, imported assets and native binaries are not committed. The
independent dirty SDK checkout is not used or modified.

For unattended GPU-path screenshots, set `REO_GPU_SHOT_EVERY_SECONDS` to an
interval from 1 to 120 seconds. The bootstrap requests final-shader readbacks
and writes at most 128 `gpu-shot-NN.bmp` files in the process working directory.
It neither shows nor focuses a window and does not initialize audio. With the
option unset, these readbacks are not requested. Capturing a frame has overhead;
do not interpret a capture-time stall as steady-state game performance.

### Silent production audio transition follow-up

The 200-second `bfp-audio-silent-11` run uses ordinary controller input, real
imported sound banks and the production PCM renderer at 48 kHz. Its private
test sink supplies callback time without initializing an audio device; all
device-status reports remain `host=0`. Unlike a test that only advances CRI
stream counters, this also advances bank sequences, envelopes and sample loops.

The route exercises menu-to-game entry, the tunnel opening movie, the tunnel
to platform load and the platform gunshot cutscene. Movies are allowed to run
for five seconds before the test presses Start. Real stop calls include menu
music with four unreturned chunks, the room transition with two unreturned
chunks, and speech with zero unreturned chunks and an accepted queued tail.
These match both paths of the independently verified RPC stop policy. The
ambient bank's active-frame reports cease at the room transition; subsequent
stream plays on a reused RNA handle are separate original play requests.
The run exits normally with zero active guest threads. It does not complete
the chapter or provide a physical-speaker listening test.

`hellfire-audio-silent-07` repeats the boiler fixture with the final six-program
default table and the same silent production PCM sink. It averages 29.98 game
updates/second at 4x/SMAA, keeps every owned window hidden, initializes no audio
device and exits normally. Neither the user SDK's edits nor desktop audio
settings are changed by these tests.

### Expanded Below Freezing Point verification

The frozen-area follow-up compares the sealed RC1 baseline with the final
six-program candidate at 4x internal resolution, SMAA and 16x anisotropy.
Both run the real production PCM mixer through the private silent sink.
The room matrix covers the low-temperature room, special research room,
chemical storage, B6 south/east passages, B7 south/east passages and chemical
disposal: eight rooms and twelve original arrival fixtures per build. Each
arrival includes idle and ordinary controller movement segments. Room-average
rates remain approximately 30 original game updates/second on both builds;
the RC1 frozen-area slowdown is not reproduced in this matrix. Movement is
limited by walls in some fixtures, so twelve entrances do not imply twelve
distinct camera views or a complete scenario playthrough.

These direct room requests leave the AI companions in their previous room.
Consequently the matrix measures the player and room effects, not a full party.
Its `REO_GAME_CLOCK_SECONDS=1200` setting also exceeds the journal's supported
maximum of 600 seconds. The external read-only original-counter observations
remain valid for average rates, but provide no accepted per-update tail
statistics. Do not infer smooth frame pacing from those averages.

A separate RC1 test disables asynchronous VIF processing and uses a valid
180-second clock journal. Steady gameplay in the low-temperature room averages
29.998 updates/second with a 34.30 ms 95th-percentile update interval; chemical
storage averages 29.994 with a 34.35 ms 95th percentile. Neither segment contains
an update interval above 45 ms. This exercise includes walking and unarmed
actions; actual handgun firing was not established and is not claimed.

Private evidence is retained in `frozen-matrix-candidate-12`,
`frozen-matrix-baseline-13`, `frozen-expanded-verification.json` and
`frozen-vfx-baseline-sync-14` under `build-ninja/issue26-verify`. The original
game counter, rather than the approximately 60 Hz presentation rate, is the
performance measure. These measurements verify the tested paths without
establishing that every reported frozen-area slowdown has been resolved.

The companion follow-up explicitly places George and Alyssa in the
low-temperature room with Kevin, allows the delayed opening cutscene to finish,
and reapplies the recorded placement before timing. Native AI and rendering
then run without further actor writes. The accepted RC1 sample keeps all three
actors active in that room for the entire 25 seconds and averages 30.019
updates/second. GPU captures show the cold fog and all three survivors, although
not every survivor is visible in every frame. Earlier attempts interrupted by
the opening movie are excluded. This is a controlled party fixture, not natural
chapter progression.

In the candidate run, George walks into the adjacent room after 17 seconds, so
its complete 25-second sample does not qualify as full-party coverage. Comparing
the common first 15 seconds instead, both builds record 450 original updates
(30.000 updates/second), with all three actors active in room 28 throughout.
Evidence is retained in `frozen-party-baseline-20`, `frozen-party-candidate-18`
and `frozen-party-common-window.json`. This additional party/fog workload also
does not reproduce the reported baseline slowdown.

### Further frozen-area reproduction attempts

The next pass adds every B4 room omitted from the earlier lower-floor matrix:
passages A/B/C, computer room, turntable, main shaft, west/east passages and
duct, alongside the two laboratory rooms. `frozen-upper-baseline-21` completes
all eleven original-arrival fixtures on RC1. Its valid native journal records
approximately 30 updates/second in each room. Passage A averages 29.80 with
occasional 50.9 ms intervals; the other long room epochs average 29.999–30.001
with 95th-percentile intervals of 33.8–34.2 ms. This does not reproduce sustained
slow motion.

`frozen-deep-baseline-22` extends the main shaft and west/east passages to two
arrivals each, longer ordinary-pad movement and controlled companion placement.
Thirty segments cover 270 measured seconds at 29.90–30.10 updates/second.
Nineteen segments retain all three actors' active flags and room membership
throughout. Companions can walk out or resume an earlier navigation action;
membership alone does not prove that all three are visible or spatially near
the player. These remain controlled fixtures rather than complete chapter
traversal. The external steering reader subsequently pins player 0 instead of
following the original global actor-loop slot, which can momentarily identify
a companion.

The output-size check also found a harness error: the standalone game starts
at 640x448 even when `REO_WINDOW_WIDTH/HEIGHT` request 1920x1080. The launcher
normally manages its window size. Thus `frozen-wide-cold-baseline-23` verifies
widescreen-camera and empty engine-cache behavior at the small output size;
it is not an accepted 1080p benchmark. `frozen-ultra-baseline-24` changes size
mid-run and is also excluded from resolution comparisons. No launcher sizing
regression is established by this standalone diagnostic behavior.

The corrected fixture checks the owned process identity, resizes only its
hidden GLFW window with `SWP_NOACTIVATE`, accounts for Windows DPI scaling and
checks that it stays hidden. `frozen-fhd-baseline-25` then confirms 1920x1080
in native GPU readbacks. At 16:9, 4x internal resolution, SMAA, forced linear
textures and 16x anisotropy, an empty private engine pipeline cache produces
one 309.1 ms active-gameplay interval in the main shaft. Its 95th percentile
is 34.28 ms, so this is an isolated hitch rather than sustained slow motion.
The evidence does not establish its cause.

`frozen-fhd-baseline-26` repeats the same four-room/six-arrival route and actual
hidden-window size with GPU screenshots and detailed VIF timing disabled.
The long main-shaft epochs average 29.999 and 30.001 updates/second, with
95th-percentile intervals of 34.07 and 34.02 ms and maxima of 38.23 and 34.96 ms.
East-passage and special-research epochs also remain at 30 updates/second.
The 309 ms hitch does not repeat. Both runs exit normally. Each uses a separate
empty engine pipeline cache; the graphics driver's own shared cache is not
cleared. The reporter's RTX 3060 differs from this host's RX 570. That difference
limits reproduction coverage but does not establish a driver defect.

The six-program candidate's first empty-cache FHD run,
`frozen-fhd-candidate-27`, records a longer slow interval in the special-research
room: 28.376 updates/second over 20.6 seconds, a 50.07 ms 95th percentile and
11.0% of intervals above 45 ms. Repeating the same candidate with its warm
engine cache (`frozen-fhd-candidate-28`) returns 29.998 updates/second and a
33.89 ms 95th percentile there. This pair does not establish either a persistent
candidate regression or the cause of the first slow interval.

### Frozen-room slowdown under GPU pressure

A fixed-view output-size probe provides a sustained rendering-load case on
both builds. Scenario 35, room 30 uses player position
`2832.0232, -1200, 4351.584`; the recorded position and six camera fields remain
unchanged throughout each probe. Original AI and particles continue normally.
Graphics stay at 16:9, 4x internal resolution, SMAA, forced linear textures and
16x anisotropy. Only the owned hidden window's client extent changes. Each
measurement lasts 20 seconds after three seconds of settling, with neutral
controller input and no actor/camera writes, GPU readbacks or detailed VIF logs.

The first attempt (`frozen-fhd-baseline-29`) confirms 30 updates/second at FHD
and small output, but Windows clamps its 4K resize; that 4K attempt is rejected.
The corrected fixture uses a hidden popup style to avoid the desktop frame's
monitor tracking limit and verifies the actual 3840x2160 client extent. It never
shows or activates the window. The popup style also remains in effect when
returning to FHD, so that return does not change both style and size.

| Build and probe | First 1920x1080 | 3840x2160 | Return to 1920x1080 | Repeat 3840x2160 |
| --- | ---: | ---: | ---: | ---: |
| RC1, `frozen-viewport-baseline-30` | 29.674 | 23.818 | 28.923 | — |
| RC2 six-program candidate, `frozen-viewport-candidate-31` | 28.723 | 23.669 | 28.022 | 22.367 |

Rates are original game updates/second; 30 is full game speed. The RC1 probe
also measures 29.122 at 640x448 between its first FHD and 4K stages. Native-clock
records corroborate the sustained 4K slowdown: its 95th-percentile interval is
66.40 ms on RC1, and 66.43/66.73 ms in the two RC2 4K stages. No journal records
are dropped or invalid. Native coverage of the first FHD stage is censored;
the external original-counter average still covers its complete 20 seconds.

The shared GPU engine is approximately 99% busy during each 4K measurement.
The test process accounts for roughly 68–73% of that engine while another GPU
application continues running. RC2 loads the already-populated RC1 engine
pipeline cache and repeats the 4K slowdown, excluding an explanation confined
to the first use of an empty engine cache. This is a concrete GPU-pressure
reproduction on this RX 570 host, not an exclusive-hardware benchmark or proof
of the reporter's exact RTX 3060 configuration. It remains present in RC2;
the CPU-side VU improvements do not cover this rendering-load case.

Evidence includes `viewport-probe.json`, `viewport-analysis.json`, native clock
and frame-pacing CSVs, resource samples and hidden-window resize receipts in
the two viewport session folders. Large readbacks and private pipeline caches
remain private alongside the raw metric files; no owned artwork or game code is
added to the repository.

### Presentation backpressure mitigation

The renderer now retires obsolete progressive display markers when they are
more than three host VBlanks behind the live clock, or three behind after
the previous eligible marker was two behind. A steady two- or three-tick
offset alone does not trigger retirement. It submits all preceding
guest GS work and preserves every GIF packet, DMA and synchronization event.
It omits the stale circuit merge and host post-processing/presentation, keeping
the last immutable published picture until a new picture is ready. An intentional
black screen still produces a normal picture. SDK patch 0116 documents and
implements this empty-frame publication contract.

This is limited to progressive output. Interlaced fields, mode transitions,
EXTWRITE and explicit diagnostic readbacks keep the original path. No more than
two consecutive markers may be retired, so rendering cannot starve. Offline
replays have no live-clock callback and retain their original behavior.
`REO_SKIP_STALE_SCANOUT=0` disables the mitigation for comparison.

Two runs of the same executable and room-entry fixture compare that switch.
The player remains at `2811.375, -1200, 4353.8252`; sampled position and all six
camera fields remain constant throughout each 20-second measurement. Both use
4x internal resolution, SMAA and verified hidden output extents.

| Probe | First FHD | First 4K | Repeat FHD | Repeat 4K |
| --- | ---: | ---: | ---: | ---: |
| Disabled, `gpu-stale-off-38` | 7.156 | 5.805 | 10.408 | 5.805 |
| Enabled, `gpu-stale-on-37` | 10.458 | 8.757 | 13.161 | 11.459 |

These are original game updates per second. The GPU remains about 93–99% busy,
with another application consuming most of its time. The test process receives
roughly 22–31% of the busiest engine during these stages. This is a practical
backpressure mitigation, not an exclusive benchmark or evidence that the
reporter's exact slowdown is completely resolved. The remaining upscaled
GPU-pressure slowdown is still open. The enabled run includes bounded visual
readbacks; the disabled run omits them. All native processes exit normally.

At 1x internal resolution, post-AA off and a verified 640x448 hidden output,
`gpu-native-movie41` measures 600 original updates in 19.984 seconds (30.024/s)
in the same room. The GPU movie option is enabled for this run. This is a
compatibility check at native resolution, not a performance estimate for 4x/4K.

`tools/parallel_gs_backend/scanout_pacing_check.cpp` adds 148 real GPU checks.
It compares actual readback pixels with an unpaced reference while alternating
raw GIF and direct-register drawing, exercising skipped markers, mode changes,
interlaced history, reset, diagnostic capture, forced readback and blank output.
It also checks the consecutive-skip bound. Both 1x and 4x checks pass on the
RX 570. The fixture opens no window, audio device or native game runtime and
uses synthetic geometry only. Enable `REO_BUILD_GPU_GS` and
`REO_BUILD_SCANOUT_PACING_CHECK` in the normal Windows CMake build, then build
and run target `reo_scanout_pacing_check`. An optional
`REO_PIPELINE_CACHE_FILE` should point to a private test cache.

Stencil-culling, unchanged-frame caching and reduced GPU checkpoint detail
were also investigated privately. They are not included: the evidence did not
establish a sufficient live benefit. The crash-checkpoint compatibility
workaround and requested rendering quality remain unchanged.

### Additional frozen-lab VU coverage

The follow-up VU census finds another interpreted image in the frozen-room
route: `65d42faf847a20b9df414f281d757b64c3932eccfe8cc18a59ed9edb527c3905`
(census key `ca43537919fe633e`). In the six-program run it accounts for 429.80 ms,
or 6.8% of sampled VU execution time over 20 seconds. Its compiled implementation
already exists in the experimental catalogue; it is now enabled by default.
The catalogue still contains 12 exact images, with seven enabled by default.

`bfp-effect-capture-48` collects 128 original launches in scenario 35, room 28,
using a full-image filter and the original room field as a capture gate. The
captured entry counts are 31 at PC 0, 31 at 88, 30 at 296 and 36 at 1296. These
cover all four registered entries. The production interpreter replay and the
new default table agree on all 632 state bytes, all 16 KiB of data, and both
ordered GIF streams: 121 packets containing 148,432 bytes. Five replay rounds
have median times of 3.7865 ms interpreted and 1.1096 ms compiled. That is a
program replay improvement, not a claim of a comparable game frame-rate gain.

Another 545 earlier frozen-area and Hellfire captures pass with the new table.
Generated instruction bodies are identical to the six-program factory; only
the default descriptor list changes. Existing native geometry kernels retain
priority, and unknown images or entries retain the interpreter fallback. No
SDK, shader, rendering-quality or game-clock changes are included in this
follow-up. Captures and generated game code remain private under
`build-ninja/issue26-verify`.

The seven-program native run, `bfp-vu7-candidate-49`, reports 100% compiled
pair coverage for this image (12,453 launches, 109.26 ms over its 20-second
census). The earlier six-program run records 12,354 launches and 429.80 ms.
Other programs also run faster in the later session, so these separate-session
times are not an isolated performance benchmark. The complete replay above
provides the controlled comparison. The native frozen-lab / chemical-storage /
frozen-lab route measures 29.941 / 30.035 / 29.991 original game updates per
second at 4x internal resolution with forced bilinear filtering. It exits
normally. This verifies the additional compiled path and local compatibility;
the reporter's exact RTX 3060 configuration remains unverified, and the
previously documented GPU-pressure case is not declared resolved.

## Outbreak live-recording follow-up (2026-11-03)

A local File #1 session on the RX 570, QHD output, 4x internal resolution, SMAA
and 16x anisotropy produced eight completed incident bundles without dropped
telemetry. Seven triggers were missing actor observations, which do not establish
seven hangs. The other trigger was in scenario 1, room 21: the actor-sampled
original clock advanced 0.800 game seconds across a 2.000-second host window.
Presentation continued near 60 observations/s. The responsible worker/function
is not established by those records.

Reanalysis using sensitive thresholds identifies an individual 1232.7 ms
original-clock update interval, another 83.7 ms interval, and a 40.9 ms frame
capture scope. These intervals explain why a displayed FPS average can hide
brief problems. They do not establish that the clock interruption and all
reported in-engine cutscene lag share one cause. In particular, missing hooks
and original game state transitions remain relevant limitations.

The executed source-build executable registered zero whole-program VU defaults.
Its selected local factory predates the approved-default-table interface; the
current File #1 metadata marks seven exact programs for normal use. The candidate
reconstructs the current twelve-image catalogue from the verified owned ELF and
selects only those seven approved programs. No unmarked image/entry is admitted,
and unknown code retains the interpreter. Rendering quality, original game-clock
rules and experimental rendering/VU environment switches are unchanged.

Edition-specific `REO_VU_WHOLE_FILE1_SOURCE` / `REO_VU_WHOLE_FILE2_SOURCE` CMake
inputs prevent correcting one edition's factory from changing the other. CMake
warns when a supplied legacy factory cannot provide approved defaults. The build
guide documents reconstruction without an experimental enable switch. The new
native `--check-vu-defaults` entry point verifies registration before constructing
any runtime, window, audio device, guest state or input path; the rebuilt File #1
candidate reports seven default programs.

The current production-interpreter replay passes 1598 saved launches across four
of the approved images and all their admitted entry points. It compares all 632
VU state bytes, 16 KiB of data, and 2154 ordered graphics packets (2637600 bytes).
Five replay rounds have median times of 88.1475 ms interpreted and 18.6705 ms
compiled, about 4.72x faster for that captured VU workload. The other three
approved images retain their previously documented admission; this local replay
is not claimed to cover them. No new experimental program is promoted.

This is a candidate correction to missing approved optimization in the local
build, not a confirmed fix of the original room-21 incident. The automated
gameplay route was not completed, so there is no new affected-scene baseline /
candidate timing comparison. A user retest of the later Outbreak rooms and
in-engine cutscenes is still required. Sensitive detection and a bounded
continuous session trace are available for that retest; see
[live slowdown recording](LIVE_SLOWDOWN_CHECKER.md).

## CRI disc-read freezes (2026-11-03)

Two File #1 sessions on the RX 570 host showed isolated 157/227 ms and 187/502 ms
freezes while guest thread 6 (entry `0x12AD70`) owned the emulated CPU. Thread 6
runs CRI's server dispatcher `0x141E20` for server id 4 (callback `0x12A1C8` ->
`0x12A020`). Its step 3 (`0x137D80`) issues `sceCdRead` (`0x101788`), whose HLE
`SifCallRpc` reads sectors from the ISO synchronously in `reo_hw_bridge.cpp`.
In the second session the host reads of 25 and 108 sectors at LSN 976584/976609
took 187 and 502 ms (ISO on a SATA SSD, uncompressed; the cause of the host stall
is unknown), and every other guest thread waited for them.

A first candidate released guest execution (`GuestExecutionReleaseScope`)
during the host sector read. It passed a 35-second title-boot A/B with a
150 ms injected delay (7 vs 51 steady-state `[vblank-slow]` events), but
deadlocked in gameplay: `SifCallRpc` holds `g_sif_call_rpc_mutex` around the
bridge handler, so another guest thread entering an RPC during the read held the
guest lock while waiting for that mutex, and thread 6 could not reacquire the
guest lock (session 20261103-223413-870: vsync stopped, `pc6=0x1179E8`,
`ra=0x101908`). The release was removed; the read is synchronous again. A correct
fix must complete the read without holding the RPC mutex across a guest-lock
reacquire, for example by deferring the cdvdfsv read and its end callback.
`CDVD::read_sectors` keeps its internal mutex; the test-only
`REO_CD_READ_TEST_DELAY_MS` adds a delay to each read.

`recomp/overrides/reo_cd_async.h` now completes File #1's `sceCdRead`
asynchronously. It binds `SifCallRpc` (`0x1179E8`) and matches only the exact
call at return address `0x101908` (client `0x208AD0`, rpc 1, no-wait, send
`0x207A00`/0x18, end callback `0x1004D8`, `endParam` from `sp+0`, instruction
words checked at bootstrap). It writes the same client fields as the HLE call,
returns 0 immediately and queues the read. A host worker reads the sectors
without guest execution or the RPC mutex, then runs `0x1004D8(endParam)` under
`GuestExecutionScope` on a reserved async stack, as alarm callbacks do. Until
then `sceCdRead`'s busy word `0x207934` stays set, so `sceCdSync(1)` reports busy
and `sceCdSync(0)` waits in `DelayThread`. Every other RPC uses the HLE.
`REO_CD_ASYNC=0` restores the synchronous read.

With 150 ms injected per read, the automated `REO_TEST_ROUTE=gameplay` run
reached gameplay in both modes (89.2 s async, 90.9 s synchronous). After startup
the async run logged 4 `[vblank-slow]` events (max 20 ms, none owned by thread 6)
and 1 of 113 seconds below 55 vsyncs. The synchronous run logged 174 (max 158 ms,
153 owned by thread 6) and 50 of 129 seconds below 55. Vsync never stopped in
either run.

A 17-minute manual session (20261103-230211-943, build `23cf2f26`, 4x internal
resolution) used the async path for every `sceCdRead` (40 logged reads ok, no
synchronous CDN reads) and logged no `[vblank-slow]` event. Thread 6 owned at
most 11 ms per second (previously 161-507 ms in freeze seconds), and the longest
original update interval was 56 ms. No host read reached 20 ms in that session,
so it confirms stability, not behavior under a stalled host disk; the injected
delay runs above cover that case.

Developer > "Audio and disc service stalls" (`REO_CRI_SERVER_SLOW_MS=20`) enables
`recomp/overrides/reo_cri_server_observer.h`: per-dispatch owned time for each CRI
server, step times for ids 2 and 4, the game's own step-3 markers (`0x138208`)
and HLE RPC time, plus `[HW-BRIDGE:CDN] slow read` lines. Owned time includes a
released host read, which is neither owned nor waiting in the scheduler's terms.

The observer also times parts of the movie server (id 6, callback `0x163E20`
registered by movie setup `0x15E818`) and the audio server (id 2), and samples
the dispatching thread's guest PC about every millisecond during each observed
dispatch (generated code stores `ctx->pc` before every instruction). In
automated route runs the movie server held about 0.42 s at every movie start,
almost all in `0x1640D8`; 177 of 240 PC samples were in `WaitSema`, so that
time is blocking with guest execution released, not a freeze, and no
`[vblank-slow]` accompanied it. Time blocked in such syscalls still counts in
`own_ms`; the PC samples distinguish it. The audio server occasionally held
the CPU for 0.1-1.5 s (`[vblank-slow]` owner thread 5). Samples placed it in
`sceSifSetDma` (`0x1149E0`) from the DTX pump, and temporary runtime timing put
one 399 ms case entirely in the runtime's `dtxApplySjxPayload`, not in lock
contention or stream consumption. After that capture the stall did not recur
in 22 further route runs, so its exact sub-cause is not established.
