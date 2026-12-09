# RC2 native networking

RC2 adds a room-negotiated extension beside the original SN@P gameplay channel.
This is experimental multiplayer work. A successful build or socket fixture
does not establish complete scenario synchronization.

## Compatibility and transport

`REO_NETCODE=auto` is the native launch default. `legacy` suppresses negotiation.
The native transport probes only after a real KICS login; an unsupported server
gets at most three probes per attempt. All original authentication and service
selection still run. Extensions use the same game UDP socket and selected server
endpoint, with no additional port or separate account system.

The server accepts an extension only when both its SID and source endpoint match
an admitted Outbreak session. Capabilities have five-second leases. In a waiting
room, every member must acknowledge the same roster epoch. When the original host
closes the room for scenario start, the server freezes enhanced or legacy mode.
A legacy member, expired lease or missing acknowledgement chooses legacy for the
whole room. New members cannot enable features in a running scenario.

A negotiated instance nonce permits UDP port rebinding on the same host while
preserving the original reliable queues. A new logical login fences old native
packets with a new epoch and switches that running scenario to legacy mode.

Features are intersected independently: 1 = faster batches, 2 = motion,
4 = typed reliable events, 8 = world checks/refresh. Client health expires after
2.5 seconds without valid server status. Existing original replication remains
available when a motion stream becomes stale. Offline launches retain the
original intervals; legacy native File #1 retains RC1's 500 ms interval.

The transport retains the original SDK's 16-entry reliable window, ACKs and
retries. It does not tunnel that reliable stream through a second reliable
protocol. A future GameNetworkingSockets integration would require separate
evaluation; RC2 does not depend on Steam or its relay service.

## Motion and critical events

Enhanced rooms use 100 ms opportunities to drain the original reliable batch
queue. This is not a 10 Hz world simulation. Before a batch can carry a message,
File #1 `1C6C10` must move it out of the outgoing queue. That step fills the
send cursors and the host's own receive cursor (`1C6E70`). It runs only when its
elapsed time `335074` reaches the constant at `252D70`, 0.2667 s (8 updates).
Until the tenth test this capped every original message at that rate. Enhanced
mode now sets that constant to 0.09 s (three updates), and other modes restore
the original. Only `1C6C10` reads it. Player position/yaw samples are
independent, replaceable UDP updates, one per game update (30 Hz). The receiver rejects old
sequences, duplicates, invalid positions, other epochs and conflicting actor
ownership. Buffers are bounded to 32 samples per actor. Interpolation uses sender
time relative to arrival, with a 50–150 ms buffer adapted to observed jitter;
remote PCs do not need synchronized clocks. Stale samples stop after 300 ms.
Pause/loading and room changes invalidate samples. The original scripted-movement
exceptions remain in the guest correction handler.

Remote players walked unevenly on the other screen (also in the original build):
- Samples are stamped with the capture time and sent once per capture. Resending
  the same pose with a later stamp made the walk stop and jump ("skipping").
- The playout clock only moves forward (it eases toward `now - offset - buffer`
  by at most 2 ms per step) and extrapolates up to one interval past the newest
  sample.
- `correction()` writes the target one update ahead with 2 steps left (`D90`).
  With 1 step the actor landed exactly on the target, `663C00` then took the
  walk bearing from a zero vector, and in some directions the player walked
  backward (substate 9) while moving forward.

Remote aiming: the other screen showed single shots but never a raised weapon.
- The sender's state-record filter `6651F0` drops raising (2.0/2.1) and lowering
  (2.7); only shots and other weapon steps (2.2, 2.8, ...) were sent.
- A remote player's action handlers never run online (`66B500` skips them); only
  its motion steps run (`678130`, action 2 in the `712C10` table). After a shot,
  reload or empty click those steps return the local player and NPCs to the aim
  loop (2.1) but lower a remote player's weapon (2.7), since nothing says the
  shooter still aims.
- Now the sender also sends raising and lowering, so older builds see both too.
  While a remote player's last state record says action 2 other than 2.7, a motion
  step that lowers its weapon returns it to the aim loop instead (2.1.0.0, then
  `667370`), as for the local player.

The guest owner feeds the original actor correction record and retains its
animation/collision gates. Original full actor packets keep their non-motion
actions; only verified position/yaw fields are temporarily adapted to the fresh
motion stream. File #2's packed X/Z fields are handled separately from File #1.
No transport thread reads or writes guest RAM.

Original world/item/door group 5 and verified enemy HP/behavior/transition/death
records in group 8 can use original reliable mode 4. Destination fields and player
group 1–4 coalescing stay under original code. The typed enemy set is
`08,09,32,33,36,59`, plus File #1 `54,55`. Other enemy subtypes retain their
original delivery mode. This is bounded coverage, not a claim that every original
event subtype has been classified.

Item and door claims: online, the pickup state machine (o2 `66CFE0`, phase 4)
waits for the session authority's answer before the prompt appears.
- Request: `67FF80` sends it through `1AFDD0` with `a2`=1.
- Decision: host `8116D0`.
- Reply: `8106D0`.
- Answer: `6801B0` writes `B34`/`B35`.
- Both legs ride the class-4 batch. `1C72F0` sends it once its accumulator
  `3351E8` reaches `235F60` and resets it after each send.
- The next three pump calls after either leg are now forced (accumulator set
  to the interval). The host still decides.
- `[ITEM-CLAIM]` lines log both legs and the forced batches with `t_us`, to
  locate any wait that remains (users reported about 2 s with a 100 ms
  interval).
- The ninth test measured each leg at 233–267 ms despite the forced batches,
  including the host's own claim, which loops back locally.
  - Cause: the 0.2667 s outgoing-queue partition above. The claim sat in
    that queue until the next partition; the forced batch had nothing new to
    send.
  - The hosted server's log showed the same: client datagrams left every
    260–300 ms, and the server relayed and ACKed them within the same
    millisecond.
  - Claim legs now also force that partition on the next three network ticks
    (hook on `1C6C10`), and enhanced mode partitions every 0.09 s.

## Owner-authoritative enemy replication (feature 16, File #1)

Before this feature, every machine ran its own enemy AI between owner messages.
Several original decisions are already owner-gated (`61EB00`, `65A890`, `65D2C0`,
`687CC0`, predicate `640640`), but distance/score choosers and contact reactions
are not, and the inbound decoder `63ACA0` writes positions immediately. A
non-owner therefore saw enemies idle, drift and then jump to the owner's position.

With feature 16 negotiated by every room member:

- The reliable pump interval (`235F60` / File #2 `2412A0`) stays at RC2's 100 ms.
  An interval of 0 was tried and broke enemies: the send pump `1C7510` skips the
  unreliable queue `1C7400` for a call whenever the reliable flush `1C72F0`
  returns -1, so attempting a reliable send on every call starved the owner's
  enemy movement/state records and the non-owner's enemies idled. Player motion
  is sent at the 30 Hz logic rate; the interpolation buffer is one update plus
  measured jitter (36–150 ms).
- After the original enemy loop `6BBBA0`, the original room owner captures every
  living enemy of the room (pool `42EB00`/`D90`; room- or registry-owned) once per
  update: spawn id `B98`, family, action bytes `+8..+B`, timers `+C/+E`, primary
  track motion `+1F2` and frame `+1E4`, position `+38`, angles `+90..+94`, health
  `+544`. Frames (`REO2` kind 8, ≤32 enemies, 36 bytes each) are unreliable and
  replaceable; the server checks that a sender only claims its own slot.
- Other members turn matching enemies into puppets
  (`network/native/enemy_sync.cpp`). Before `6BBBA0`, a changed action is written
  at its entry phase (so the original handler selects the motion and effects);
  an unchanged action receives the owner's phase, timers and animation frame. An
  action is entered once; if the local handler leaves it, the owner's exact
  action, phase and timers are restored instead of re-entering every update. A
  persistent motion mismatch replays the entry phase at most three times. Before
  `65E4A0`, the puppet's displacement is replaced with the owner's interpolated
  pose (at most one update of extrapolation for late frames). `63ACA0` keeps all
  non-pose effects but its position writes are undone for puppets.
- A reaction (primary 3) produced locally by the player's own hit is kept as a
  prediction for RTT + buffer + 100 ms (150–600 ms) or until the owner has played
  the same action and moved on; the pose then blends back over six updates
  (snapping beyond 500 units, as the original `663990` does).
- Owner-table conflicts: in a two-player test both machines' original owner
  tables (`815830`, read by `8115F0`/`1B0240`) named themselves for the same
  room, so both ran the AI and their original records overwrote each other.
  Every claim is now visible as a fresh frame stream, and the lowest claiming
  slot owns that room's enemies on every machine. A yielding machine whose table
  still names it does not publish pose/action-only records for puppets (`63ABB0`
  hook); the effective owner undoes pose/action-only records received for its
  enemies and never lets another machine's record move them (`63ACA0` guard).
  Capture happens at the start of `6BBBA0`, because the loop can be suspended
  and resumed elsewhere and its normal return was reached in only ~6% of calls.
- Second two-player test: an owner stream paused for >300 ms seven times inside
  one room; each pause dropped puppets to local AI and the resume snapped them
  back (a turned-away zombie jumped ~1 m into an attack). Receivers now hold the
  last owner pose for up to 1.5 s, and a puppet that starts following (room
  entry, resumed stream) slides into the owner's pose over six updates. The
  owner refreshes each enemy's sample right after `65E4A0` moves it, removing up
  to one update of latency. A persistent motion mismatch no longer replays the
  action's entry phase (228 replays in that test, which can run local side
  effects); the owner's motion key is applied with the original track setter
  steps of `6346C0` (`58B9A0` per unlocked track, then `58C7B0`).
- Third report: on the joining machine, zombies finished climbing out of a
  manhole and vanished. Primary 5 is the spawn/activation family (61C3E0
  `620A80`..`621200`, 6055E0, 60F710): the actor waits hidden, the owner
  activates it (record event 32), and each machine finalizes the activation
  locally (`C2B`, record `+2A`) at the end of the rise before entering (1,0).
  Forcing the puppet to the owner's (1,0) skipped that finalization and the game
  re-hid it. Puppeting now never touches an actor in primary 5 on either machine,
  or one hidden locally (`+1` = 0).
- Grabs: paired interactions link the actor to its partner (`+B24`) and copy its
  X/Z from the partner's skeleton every update. The puppet pose override fought
  that alignment (a zombie jumped onto the grabbed player). While linked to a
  player, the local paired sequence owns pose and phases; entry eases in over
  four updates and the stream resumes with a blend after release.
- Missing enemies are not created by puppeting. In the same test the joining
  machine had the same six room-owned spawn records for the room but only one
  live actor; its world digest mismatched 45 times and eight refreshes did not
  help, because refresh only updates existing actors.
- Sixth test (about 50 minutes over two matches): the network was clean (17 ms
  RTT, no reliable retries, no rejected frames). The remaining stalls came from
  admission:
  - The stream used `world_sync`'s gate, which also checks the local player: the
    UI gate `4BADEE` (pause, inventory, map, pickup) and the player record. The
    owner's AI kept running while its stream paused for 1–8 s at a time, so
    puppets froze, dropped to the original flow, and snapped forward on resume
    (an aggroed zombie teleported into its attack).
  - Admission now needs only an online gameplay room outside a transition
    (`4BADF8`). The UI and player conditions are counted, not enforced.
  - While the owner table has no owner for the room (value ≥ 4), the previous
    authority keeps publishing.
  - A producer that stops publishing a room for two updates sends three
    releases. A release is a frame with count 0, which the existing server
    already accepts. Receivers drop that claim at once instead of holding it
    for 1.5 s; when the owner left the room, that hold froze the higher slot's
    enemies about 20 times in one match.
  - A room with no live room-owned enemies is not claimed.
  - A pause of more than 150 ms that ends inside the hold slides followers to
    the owner's pose over eight updates (snap only beyond 3000 units).
  - Metrics add `enemy_releases_*`, `enemy_gate_*`, `enemy_sticky` and
    `enemy_gap_resumes`. Ownership and gate log lines carry `t_us` on the same
    clock as `network-metrics.jsonl`.
- Seventh test (v9): "enemies idle in the corner, then teleporting a lot". In
  rooms owned by the other machine, almost no enemy was puppeted. In one room
  with five spawn records, none followed for 100 s of a full-rate owner stream.
  - Cause: the primary-5 activation waits are owner-gated (`620AE0`, and
    `6084C0`/`86C0` in other families). They leave only when `1B0240(room)` is
    the local slot and the spawn's admission byte (`74F27E + 60*B98`) is set.
    Inbound record 32 only rewrites `C2B`.
  - So a non-owner's enemy stays visible in its idle wait pose at its spawn
    point, moved only by the original position records. Since the fifth test,
    puppets have skipped primary 5.
  - Each stage publishes `C2B` = secondary + 1 (0 once active), mirrored in
    `74F27A + 60*B98`. Forcing a stage without that mirror re-hid the zombies
    in the fifth test.
  - Fix: when a local primary-5 enemy stays behind the owner's stage (8 updates
    from a wait stage, 30 from others), `C2B`, its mirror and (leaving primary
    5) the visible byte are aligned first. The enemy then enters the owner's
    primary-5 stage, which plays locally, or the owner's action as a puppet.
  - A sticky claim (table owner ≥ 4) now yields to any other claim, since that
    machine's table names it.
  - Metrics add `enemy_skip_*`, `enemy_dead_pose` and
    `enemy_spawn_catch_ups`. A `census` line every 5 s lists why followed-room
    enemies are not puppets.
- Eighth test (v11), user in slot 0: "zombies stand still, aggro only up close,
  attack once and stand still again".
  - The census showed 7 live enemies in the room. Six were registry-owned
    (`B9A`≠0, entity registry kind 2, id `B98`) and had never been replicated,
    so they ran the original non-owner flow.
  - Ownership moved to the other player when this machine reloaded the room. The
    host appends arrivals at the end of a room's owner row (`811140`), so first
    come stays owner, but a reload drops and re-adds the player. The new owner's
    copies of those six zombies were original non-owner copies, idle at their
    spawn points.
  - Registry ownership of kind 2 is derived from `1B0240` of the entity's room
    (`6813C0`, refreshed by `6814E0`). The owner-gated AI sites consult
    `1B0240` too.
  - Registry-owned enemies are now captured, puppeted and guarded like
    room-owned ones. An owner change then continues from the same mirrored
    state on both machines.
- Ninth test (v13, three players, 80 minutes):
  - About 18,500 ready updates (~10 min) had no effective owner: the room's
    owner row named a player who did not stream it, and nobody else claimed it.
  - Once this lasted 136 s in a room with four live zombies. That player's
    motion was arriving, but they were not in the room; the stream started only
    when they walked in.
  - Without a claim, every machine runs the original non-owner flow there: idle
    at spawn, reacting only up close, snapping to records.
  - Limbo takeover: a room with live enemies and no claim is claimed after
    0.3 s if the named owner's motion stream is absent or in another room, or
    after 1.5 s otherwise.
  - During a takeover, `1B0240` reports the local slot for that room. The
    original owner-gated AI, publisher and registry run here, and the room is
    streamed.
  - A lower slot's claim, the row naming this machine, or leaving the room ends
    the takeover (`enemy_takeovers`, `enemy_takeover_updates`).
- Stale paired links (tenth fix, after the ninth test): an aggroed zombie
  walking at a player teleported into its attack.
  - The census showed one zombie per room classified as "paired with a player"
    for 95–105 s, in rooms 47 and 35. Rooms 41 and 29 showed shorter stretches.
  - "Paired" meant enemy `+B24` names a player. The player's paired response
    (player action 5: `640A50`, table `711730`, states `640B00..64A6D0`) writes
    `+B24` in its phase 0, and nothing clears it on release.
  - While classified like that, the zombie left the stream for the original
    non-owner flow. That flow walks toward the owner's delayed records and snaps
    onto the attack record.
  - A paired interaction is now live only while the named player is in action 5
    and the player's partner resolves to this enemy. The partner is player
    `+B1D`, a spawn id mapped through `74F251 + 60*id`, as every paired response
    does.
  - Stale links are followed as puppets (`enemy_stale_links`, census
    `stale-links`). After a real release, the puppet slides back to the owner's
    pose over 8 updates, with a snap limit of 1500.
  - Diagnostics: `[ENEMY-JUMP]` logs any visible enemy that moves more than 200
    units in one update, in any role, owner included. Each line carries who
    placed it, its gap to the owner's pose, its state and motion before and
    after, and its link (`enemy_jumps`).
  - `[ENEMY-SYNC] follow` logs any puppet that starts following more than 200
    units from the owner's pose.
- Primary 5 is not a spawn stage for every family. The boss (family 43, class
  update `6F18A0` through `70AA50`/`70AB20`) uses it as an ordinary combat action
  (`6F3BD0` → `73C148`: no owner gate, no `C2B`, no visibility change) and passes
  through it for an update or two. Treated as a spawn, the puppet stopped
  following for up to a second while the local AI ran, then slid back into the
  owner's pose. That family's primary 5 is now followed like any other action.
- Death and revival remain with the original reliable records; puppets with
  zero health only follow the pose. File #2 keeps the original behaviour. An
  owner change simply stops or starts puppeting; the new owner continues from
  the last applied state.

Not implemented: authority following the enemy's target player (the original
owner-gated sites all consult the room owner), missing-actor construction, and a
File #2 layout. `network-metrics.jsonl` adds `enemy_*` counters (frames sent,
received, rejected, puppets, predictions, motion mismatches, entry replays and
receiver restores, plus the admission, release and resume counters above; all
but the frame counts only with diagnostics on, see below). The
release and admission changes have not been played yet. Still open from the
sixth test:
- A room is left unowned when its table owner has not arrived yet: 4–5 s,
  three times.
- About 95 ms of pipeline delay per direction.
- Only 25 local hit predictions in 50 minutes.

## World consistency and repair

The original game's per-room actor authority supplies the digest; it is not
necessarily the launcher host. A canonical checksum covers initialized, room-owned
spawn records' stable identity, family/variant, HP/max HP, room and lifecycle.
Renderer slots, pointers, positions, clocks and transient AI flags are excluded.
Three successive mismatches can request a refresh, limited to once per five
seconds. The request is routed only to the authenticated native owner; original
guest authority and room checks are repeated before any original helper runs.

Repair generates fresh original packets for existing living same-room actors:
an absolute state subtype already observed for that entity, followed by absolute
HP subtype 8. Packets enter the original reliable queue, preserving ordering with
its events. Cached damage/pickup packets and the dormant subtype 0 are never
replayed. Refresh work is bounded, leaves queue headroom and restores the guest
context/stack. Unsupported helpers disable optional refresh with a diagnostic.

**Missing actor construction, death/revival reconstruction, inventories and full
script/room baselines are not implemented.** A matching digest does not prove
that renderer actors or all scenario state match. Refresh cannot reconstruct an
enemy whose allocation/model lifecycle has not been verified. Those cases retain
the original game behavior and require further investigation.

## Measurements and checks

Online launcher sessions write `network-metrics.jsonl`: RTT, arrival jitter,
interpolation delay, motion counts/rejections, reliable pending age/retries,
event promotions and world-refresh counters. Hosted servers write the same
filename in their state folder, reporting transport queue depth and RTT estimates.
These files contain metadata, not authentication payloads. Render FPS is separate
from these networking measurements.

Diagnostic log lines (`[ENEMY-*]`, `[ITEM-CLAIM]`, `[REMOTE-PLAYER]`,
`[SKIP-VOTE]`, per-read `[FAST-LOAD]`, per-step `[FAST-MEMCARD]`) and the
per-cause `enemy_*` metrics are off for players. They are on with the
launcher's Developer "Transport log" option (`REO_NET_TRACE`) or
`OUTBREAK_DEBUG_LOGS=1`; one-time install and warning lines always print.

`tools/native_netcode_check/run.bat` checks wire framing, compatibility, ownership,
freshness, canonical digests and deterministic three-peer impairment scenarios.
The latter exercise 50–200 ms RTT, ±15 ms one-way jitter, 1–5% loss and 5%
duplication, with separate sequence/reordering checks; their results measure the fixture's motion age, not an
Internet gameplay guarantee. `tools/netcode_lab/udp_impairment.py` supplies a
loopback-only real-client gameplay proxy with dynamically adjustable profiles.
Keep bootstrap direct: its login protocol advertises its actual service port.
To impair only one client of a server hosted on the same PC, start that client
with `OUTBREAK_TEST_UDP_RELAY=9091:19091` and the proxy with `--port 19091:9091`.
The native transport then switches to loopback and sends that client's
game-service UDP (original and REO2) to the proxy. It presents the replies as
coming from the server's game port, so the original SDK peer check still
passes. Bootstrap, APP and HTTP stay direct. The variable is deliberately not
`REO_*`, because the launcher strips those, so it reaches only a game whose
launcher inherited it.

The mixed fallback run preceded the lifetime-only ownership fix; all final
enhanced runs use the fixed binaries.

Local acceptance uses real original logins, lobby entry, scenario start, guest
position reads and ordinary window-close requests. Final builds retain clean RC1
SDK headers/libraries; the unrelated dirty SDK checkout is excluded.

| Edition | Clients | Mode | Movement, impairment and shutdown |
| --- | ---: | --- | --- |
| File #1 | 2 | Enhanced | Passed; both exit codes zero |
| File #1 | 4 | Enhanced | Passed; all four exit codes zero |
| File #2 | 2 | Enhanced | Passed; both exit codes zero |
| File #2 | 4 | Enhanced | Passed; all four exit codes zero |
| File #1 | 2 | Mixed native/legacy | Passed; whole room legacy, both exit codes zero |

The real proxy profile is 100 ms RTT, 15 ms jitter, 3% loss, 2% duplication and
5% reordering. Both editions matched settled positions on every peer after
controlled reciprocal movement. Enhanced rooms used 100 ms batch intervals;
the mixed room retained 500 ms intervals and sent no native motion.

Existing-actor HP repair was tested separately in four-player rooms. File #1's
non-authority persistent HP fault, 620 to 619, returned to 620 on all four clients.
File #2's fault, 480 to 479, returned to 480 in both persistent records and live
actors, with matching canonical digests. Each case requested a refresh from the
original room authority (player 3 in these runs), which emitted two fresh original
reliable packets. Purely kinematic enemy datagrams were selectively dropped while
ACKs, reliable traffic and mixed records remained available. These tests establish
the bounded existing-actor path, not missing-actor or complete world reconstruction.

The File #2 run exposed a shutdown lifetime bug. Crash dumps placed the invalid
sample-deque operation in `State::reset`, called by transport teardown after the
function-local state was destroyed. The transport now retains shared ownership.
An isolated regression with identical test code and the game compiler crashes
with `0xc0000374` using the old ownership and exits zero with the fix. The socket
checker populates the mailbox after local transports are destroyed, then checks
process teardown through a longer-lived global transport. Final game runs above
use that ownership fix.

Local automated checks pass: 21,667 native assertions, 510 real TCP/UDP/APP
transport checks (498 without a separate APP service), 24 native server tests,
100 relevant upstream Outbreak/reliability/runtime tests, 104 local-build tool
tests (11 skips), 63 co-op harness tests (one skip), ten impairment-fixture tests,
and 1,226 launcher checks. The full upstream suite is not claimed to pass.

These are bounded loopback and synthetic checks. Complete scenarios, critical
interactions, room/script transitions, missing-actor recovery, long sessions and
real Internet conditions still require broader validation before release.

### Traffic measurement

Matched four-player File #1 runs used the same native binary, fresh cards, the
same introductory room and two 1.2-second movement inputs. Each measurement
covered approximately 31 seconds after login, scenario entry and warmup, without
injected impairment. These are lightly active samples, not peak combat or loss
budgets. Legacy here means all four clients forced `REO_NETCODE=legacy` on the
same build/server, rather than a comparison against a different RC1 executable.

| Mode | Mean player upload | Mean player download | Total host upload |
| --- | ---: | ---: | ---: |
| Legacy | 0.40 KB/s | 0.59 KB/s | 2.38 KB/s |
| Enhanced | 2.12 KB/s | 5.50 KB/s | 21.99 KB/s |

Units are decimal KB/s. The loopback proxy counts original and native UDP
datagrams without retaining their contents, and adds an estimated 28-byte
IPv4/UDP header per datagram. It excludes Ethernet, tunnels, the proxy's extra
hop and bootstrap/APP/signup traffic. Rates are averages across the four players.

The increase is approximately 5.3 times upload and 9.3 times download in this
quiet scene, from a small baseline. Most added bytes are the intended 20 Hz
motion stream: about 1.56 KB/s upload and 4.68 KB/s download per player in a
four-player room, including the estimated headers. Faster batch opportunities
do not multiply all original traffic by five; original traffic measured about
0.39/0.58 KB/s per player in the enhanced run. Busy scenarios, retransmissions,
additional transport overhead and large public servers require further profiling.
