# Developer tools

Keep build tools and regression checks in source control. Their output, captures, and machine-specific experiments belong in ignored build directories.

| Area | Tools |
| --- | --- |
| Dependencies and game build | `setup_deps.ps1`, `iso_extract/`, `elf_analyze/` |
| Recompilation and overlays | `overlay_extract.py`, `overlay_recomp.py`, `extra_recomp.py`, Ghidra export scripts |
| Interactive and smoke runs | `play.ps1`, `smoke_test.ps1` |
| CPU, DMA and scheduling checks | `runtime_selftest/`, `thread_wakeup_check/`, `vif*_check/`, `vu*_check/` |
| Graphics and movie checks | `gs*_check/`, `parallel_gs_check/`, `ipu_selftest/`, `resident_reset_check/` |
| Graphics implementation | `parallel_gs_backend/`, `gpu_backend_bridge/`, `vu_whole_aot/` |
| Internal resolution | `parallel_gs_backend/internal_resolution_check.cpp` (Native / 2× raw GPU scanout, startup display guard and distinct 3D subpixels; requires matching renderer headers/libraries) |
| Performance counter | `parallel_gs_backend/performance_check.cpp` (measured present/update rates, frame intervals, duplicate actor callbacks, counter wrap/reset and stopped updates) |
| Vertical sync | `display_sync_check/run.bat` (On/Off/Adaptive policy, NTSC cadence, refresh changes and Vulkan mode fallbacks; Vulkan headers only, no game data or GPU required) |
| Read-only diagnostics | `ps2_debug/`, `ext_sampler/`, timing/audio analysis scripts |
| Native co-op | `coop_playtest/`, `snap_iop_check/`, `netcnf_profile_check/`, `usb_keyboard_check/`, `ee_count_check/` |
| Controller rumble | `input_rumble_check/` (native libpad2 packets), shared Windows service checks (`dotnet run --project launcher/cross-tests -c Release -- --windows-services-check`) (adapter, routing and HID reports) |
| Linux input | `linux_input_check/` (keyboard, mouse buttons, gamepad mapping, `REO_LINUX_*` overrides and rumble with simulated GLFW and evdev; no controller required) |
| Linux presentation | `linux_present_check` in `parallel_gs_check/` (Xlib swapchain, resize, color and letterbox; requires an X server and Vulkan, software Vulkan is enough) |
| Fullscreen cursor | `fullscreen_cursor_check/` (native window procedure and desktop focus transitions) |
| Audio volume | `audio_mixer_check/` (actual CRI/bank mixing, isolated gains and muted playback timing), shared Windows service checks (`dotnet run --project launcher/cross-tests -c Release -- --windows-services-check`) (settings and live-control mapping) |

Individual check directories describe their requirements. Several use a locally built runtime or GPU backend and are not standalone unit tests. Build against matching headers and libraries; keep game captures local.

The Hellfire overlay-entry regression uses authored synthetic instructions only:

```powershell
$env:REO_TEST_RECOMPILER = '<path to the patched ps2_recomp.exe>'
python -m unittest discover -s tools/local_build -p test_overlay_entries.py -v
```

Without `REO_TEST_RECOMPILER`, the function-map check still runs and the generator
integration check is skipped. See [scenario runtime investigation](../docs/SCENARIO_RUNTIME.md)
for the issue #26 evidence and remaining gameplay checks.

`ps2_debug` utilities use PCSX2 PINE for reference captures. They are developer tooling, not a dependency of the native launcher. Private handoffs and agent-specific build scripts are excluded from publication.
