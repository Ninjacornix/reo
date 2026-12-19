# Native Linux build (File #1)

The Linux port compiles the game natively on x86-64 from your own disc. Nothing is
emulated and Wine is not used. The graphics path is the same paraLLEl-GS Vulkan renderer
as on Windows. Its final image goes to the game window through a Vulkan X11 surface.
On a Wayland desktop that window runs through XWayland, which every mainstream desktop
provides. Raylib (with its bundled GLFW, pinned to X11) supplies the window, keyboard,
mouse and audio. Game controllers go through SDL2, which knows far more pads than GLFW
(for example newer Xbox Elite Series 2 firmware) and supports rumble.

Only **File #1** (NTSC-U v2.00, `SLUS-207.65`) builds on Linux so far. File #2 still
needs its own build script.

## What you need

Tested on Fedora 44 (x86-64) with an AMD Radeon RX 7900 XT (Mesa RADV, Vulkan 1.4).

```sh
sudo dnf install git cmake ninja-build python3 clang glslang spirv-tools \
    vulkan-headers vulkan-loader-devel libX11-devel libXrandr-devel libXinerama-devel \
    libXcursor-devel libXi-devel mesa-libGL-devel dotnet-sdk-10.0 sdl2-compat-devel
```

On Debian/Ubuntu the equivalent packages are `clang glslang-tools spirv-tools
libvulkan-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
libgl-dev libsdl2-dev`, plus the .NET 10 SDK. You also need a working Vulkan driver
(Mesa RADV/ANV or the NVIDIA proprietary driver) and Python 3.11 or newer.

## Build and play from the launcher

1. Build the launcher and its controller bridge:

   ```sh
   dotnet publish launcher/desktop -c Release -r linux-x64 --self-contained -o build-launcher/linux-x64
   c++ -std=c++17 -shared -fPIC launcher/desktop/Platform/controllers_sdl.cpp \
       $(sdl2-config --cflags --libs) -o build-launcher/linux-x64/libReo.Platform.so
   git checkout -- launcher/desktop/packages.lock.json   # publishing rewrites the lock file's RID section
   ```

2. Start `build-launcher/linux-x64/Outbreak.Launcher` and pick **Choose ISO** on the
   Play tab (or in Game files).
3. Once the disc is verified, the Play tab shows **Build the game** with a **Build
   game** button, the same as the Windows release. Press it. The launcher imports the
   disc, then runs `tools/linux/build.py` and shows its progress. The script's full
   output is kept in `build-linux/launcher-build.log`.
4. When the build finishes, the Play tab shows the game as ready. Press **Play**.
5. To compile the game again (after pulling an update, or if a build went wrong), press
   **Rebuild game** next to **Choose ISO** in Game files. The current game is replaced
   only when the new build finishes.

The first build downloads the pinned PS2Recomp, paraLLEl-GS, Granite, ELFIO and
toml11 sources. It then recompiles the whole game program, which is a few thousand C++
files. On a 16-core machine that takes roughly 15–25 minutes. Later builds reuse what
is already there.

## Build from the command line

```sh
python3 tools/linux/build.py --iso "/path/to/Resident Evil - Outbreak (USA) (v2.00).iso"
```

Options: `--jobs N` (default: CPU count minus 2), `--build DIR` (default `build-linux/`),
`--deps-only` (fetch and patch dependencies, then stop) and `--vulkan-min X.Y.Z`.

When the runtime patches change (after a pull), the script undoes the series it applied
last time (a copy is kept in the dependency's git directory as `reo-linux-applied-patches`)
and applies the new one. If a patched dependency has edits of your own, it stops instead
and leaves them in place.
The result is `build-linux/game/recomp/reo_recomp`, plus `build-linux/native-build.json`,
which the launcher reads to find the game.

All disc-derived code stays in git-ignored places: `build-linux/` and the
`recomp/config/output*` links into it. Never commit them.

## How the Linux port fits together

| Piece | Where |
| --- | --- |
| Build script (dependencies, generation, compile) | `tools/linux/build.py`; pins and patching are shared with `tools/macos/build.py` |
| Linux libraries and presenter flags | `cmake/ReoLinux.cmake`, Linux branches in `recomp/CMakeLists.txt` |
| X11 window handle for the presenter, and its CMake option `PS2X_LINUX_XLIB_PRESENT` | `third_party/patches/ps2recomp/0138-linux-xlib-presentation-target.patch`, `tools/parallel_gs_backend/linux/presentation_window.cpp` |
| Vulkan presentation | `tools/parallel_gs_backend/linux/resident_xlib_presenter.h` |
| Keyboard and mouse look | `runtime/input/linux_input.cpp` (raylib/GLFW) |
| Game controllers and rumble | `runtime/input/linux_input.cpp` (SDL2, same slot order as the launcher) |
| Modern camera (Fixed / Third person / First person) | `recomp/overrides/native_camera`, `native_gameplay` adapters, linked with a Release build of `game/native` in `build-linux/native` (`REO_LINUX_NATIVE_DIR`) |
| Launcher settings passed to the game (`REO_LINUX_*`) | `launcher/shared/PlatformRuntime.cs` |
| Build and Rebuild game buttons | `launcher/LinuxGameBuild.cs`, `launcher/desktop/MainWindow.Import.cs` |

The launcher passes your keyboard bindings (translated to GLFW key codes), the deadzone,
stick swap, right-stick invert, button remapping and the rumble switch. The keyboard and
every connected controller work together, whichever device is selected. With Third or
First person chosen, the right stick (or the camera keys) moves the camera, and mouse
look works as on Windows: click in the window to capture the mouse, press **C** to free
it (fullscreen captures on focus). It also passes the window size,
the fullscreen choice and the live audio/subtitle settings. Quitting from the launcher
sends SIGTERM, and the game shuts down cleanly.

## Verified so far

- `tools/linux/build.py` builds File #1 from the v2.00 disc with clang 22 on Fedora 44.
- `Outbreak.Launcher --runtime-check DIR` launches the game through the launcher's real
  game session. Vulkan paraLLEl-GS ran on RADV with the resident GPU present path, at a
  steady 60 presents per second. A scripted route went through the menus and reached
  gameplay (`[TEST-ROUTE] reached gameplay`), and the game exited cleanly with code 0.
- With `REO_CHECK_CAMERA=third` or `first`, the runtime check plays the same route with
  the modern camera on. It requires `[NATIVE-ROOM-CAMERA] installed mode=1` and keeps the
  game in gameplay for ten more seconds. Both views passed: over 300 native camera frames
  each, an Xbox One Elite 2 controller connected through SDL, and a clean exit.
- `Outbreak.Launcher --headless-check DIR` checks the Play tab. Without a game build, a
  Linux checkout offers the ISO build. With `REO_CHECK_ISO_FILE1=/path/to/iso` set, it
  also chooses the disc, presses **Build game** and waits until the game is ready. Add
  `REO_CHECK_REBUILD=1` to press **Rebuild game** afterwards as well.

## Known limits

- File #2 has no Linux build script yet.
- [Smooth camera motion](MODERN_CAMERA.md#smooth-camera-motion-60-fps), which reprojects
  the in-between frame with the depth buffer, is off on Linux. The Linux presenter binds
  an empty depth buffer and keeps warp mode 0. The camera modes themselves work, and the
  camera updates at the game's 30 Hz.
- The game window is X11 (XWayland on Wayland). A native Wayland surface is not
  implemented.
- Full scenario play-throughs, saves, online co-op and performance have not been
  validated on Linux.
