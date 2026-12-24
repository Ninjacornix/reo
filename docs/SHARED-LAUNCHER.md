# Common RC1 desktop launcher

The new desktop frontend is `launcher/desktop/Reo.Launcher.Desktop.csproj` (Avalonia,
.NET 10). Windows, macOS and Linux compile the same view and C# handlers.
`launcher/shared/Reo.Launcher.Core.csproj` links the original RC1 services, import,
settings, graphics contracts, saves, mods, cheats and asset parsers. OS adapters
handle window messages, controllers, credentials, Trash and native processes.
The game remains native code: Vulkan on Windows/Linux and MoltenVK → Metal on Mac.

## Design reference

The reference contract is preserved in `launcher/desktop/Views/Shell.reference.json`:
required control names, page text, action sources and the original source hashes.
`launcher/desktop/Views/Shell.axaml` and `Theme.axaml` are the only editable desktop views.
The WPF project, views, UI handlers and one-time migration scripts have been removed.
Historical source remains available in Git; visual comparisons use the published RC1 package.

The common code-behind is a line-by-line port of the RC1 partials: every
`launcher/desktop/MainWindow.<Area>.cs` keeps the RC1 handler names, order, wording, guards
and status messages, and the view wires the same 120 XAML event sources. `Compatibility/`
adapts WPF idioms to Avalonia without changing behaviour: `Visibility` (including `Hidden`),
keyed styles as classes, `BeginAnimation` hold/revert semantics, `StatusText`, file dialogs and
`MessageBox` (the Windows system dialog on Windows). RC1 custom controls are ported in
`Controls/`: the lit DVD (`GameDiscView`), the keepcase scene (`GameCaseView` with RC1 motion,
spotlight flicker, lighting and the 720-line cache), `BackgroundVideoPlayer` cross-fades,
`StickPlot`, the preview rotation and the storage progress window.

Theme parity notes: WPF relative gradient points are written as percentages; RC1 keyed styles
do not inherit the implicit `TextBlock`/`CheckBox` setters; `IsKeyboardFocused` maps to
`:focus`; plain `TextBox`, `ProgressBar` and `ListBox` keep their Aero2 defaults; tooltips are
off, as in RC1.

Platform adapters, not design changes: Windows-only services (Windows Firewall rules, UPnP
through HNetCfg, audio-output enumeration and graphics-card query) are skipped or replaced on macOS and Linux; wording names the Trash and the system
instead of the Recycle Bin and Windows there. The Kevin preview uses the same renderer through
`GraphicsPreviewHost`. Background movies, like RC1, only come from launcher-verified imports.

This is **not yet certified pixel-identical to WPF**. Font rasterization differs between
DirectWrite and Skia, and Segoe UI/Tahoma fall back to system faces outside Windows. Compare
actual WPF and Avalonia captures on Windows before calling the migration visually complete.

## Run and verify

```sh
dotnet run --project launcher/desktop
python3 tools/launcher/check_reference.py
dotnet run --project launcher/cross-tests
dotnet run --project launcher/desktop -- --headless-check build-launcher/captures
```

`--headless-check` uses an isolated data folder (seed it with a `settings.json` to capture
another state), disables background movies, animations and hosting, and renders inside
Avalonia's headless platform. It exercises graphics/audio settings,
fullscreen dependencies, navigation, synchronized case/disc selection, settings
round-trip, page visibility and finite bounds. Captures are local artifacts.

The opt-in integration checks use isolated save/account databases and actual native
processes. They must run on the target OS with its native game/server payload:

```sh
dotnet run --project launcher/desktop -- --service-check build-launcher/server-check
dotnet run --project launcher/desktop -- --runtime-check build-launcher/game-check
```

The service check registers a temporary account against its own four workers,
repeats registration and rejects a wrong credential. It does not access Keychain.
The game check imports the owned ISO, follows the diagnostic route to gameplay,
checks logs, and joins shutdown. It does not use existing saves.

On Windows, `--apply-update <plan.json>` runs the shared transactional installer
before UI initialization. The parent passes its selected storage to the copied
helper, and restart preserves that storage. The process regression check uses
synthetic packages and the cross-tests executable as a UI-free parent/restart
probe; it covers readiness under the parent's storage lease, cancellation,
installation, restart and malformed commands:

```powershell
dotnet publish launcher/desktop -c Release -r win-x64 --self-contained true
dotnet publish launcher/cross-tests -c Release -r win-x64 --self-contained true -o build-launcher/update-probe
dotnet launcher/desktop/bin/Release/net10.0/win-x64/Outbreak.Launcher.dll --update-worker-check build-launcher/update-check build-launcher/update-probe/Reo.Launcher.CrossTests.exe
```

Windows video playback uses the same hash-verified private FFmpeg cache as the
import converter, preparing it asynchronously when needed. Explicit bundled
FFmpeg metadata retains priority. Availability probes never download a tool.

## Packaging

On the prepared Apple Silicon checkout:

```sh
python3 tools/launcher/package.py
```

Result: `build-macos/common-launcher/Outbreak.app`. The app bundles the .NET
runtime, native game, MoltenVK, controller/Keychain adapters, FFmpeg and a separate
UI-free Python server worker. Original disc files remain outside the app. Signing
is local ad-hoc, not notarization. `--reuse-services` is only for an unchanged
previously frozen service worker. See [Mac prerequisites](MACOS.md).

On x86-64 Linux, with both sealed build kits in `build-linux-kit/file1` and `file2` and the
pinned archives in `build-linux-kit/archives` (see [LOCAL_BUILDS.md](LOCAL_BUILDS.md#linux)), and the
openSNAP checkout in `build/server/openSNAP` (see [its README](../network/server/README.md#apply-and-test)):

```sh
python3 tools/launcher/package.py --runtime linux-x64
```

Result: `build-launcher/package/RE-Outbreak-<version>-Linux-x64.tar.xz`, one portable folder
with the .NET runtime, the controller bridge, the server, both kits, licences and the project source.
The bridge is built with the kit's Clang and sysroot and contains SDL2 (pinned, downloaded
on first use). Files that both kits share are hard links, so they are stored once. Extract it
anywhere and open `RE-Outbreak.desktop` or `Outbreak.Launcher`. Imports, compiled games, settings
and memory cards stay in `$XDG_DATA_HOME/OutbreakRecomp`, outside the folder, so replacing the
folder keeps them. The package has no FFmpeg: background videos need the system's copy.
Packaging needs CMake, Ninja and a clean Git tree.

The server is the patched openSNAP source, frozen with PyInstaller and the kit's pinned Python in
a private environment under `build-launcher/package/work`. Its wheels are pinned by hash in
`tools/launcher/requirements-linux-server.txt`; update them together with
`network/server/requirements-portable.txt`. Players need neither Python nor openSNAP.

The same frontend publishes alone for Windows and Linux:

```sh
python3 tools/launcher/package.py --runtime win-x64 --publish-only
python3 tools/launcher/package.py --runtime linux-x64 --publish-only
```

These outputs are frontend builds, not complete game distributions. Windows still
needs the original controller proxy, native game/shaders and build/server kit;
the Linux publish has no SDL bridge or build kits. The new CI matrix
runs each OS's common-core and UI checks and publishes review artifacts. This
workflow also runs on `develop` and `main`.

## Remaining release validation

Windows/Linux runtime execution and side-by-side WPF image comparison require
those platforms. File #2, physical pads/rumble, co-op gameplay, Mac audio-output
selection, automatic lobby navigation, background-video transitions and update
installation need further integration work. Update checking only reports matching
platform packages. Router automation uses the Windows adapter; Mac/Linux hosts
need manual router/firewall setup. The old WPF frontend is retired; shared services and native input/movie helpers remain.
