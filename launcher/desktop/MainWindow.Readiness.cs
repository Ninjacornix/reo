using System.Diagnostics;
using System.Text.Json;

namespace Outbreak.Launcher.Desktop;

// Port of RC1 MainWindow.Readiness.cs.
public partial class MainWindow {
    const string ReleasesUrl = "https://github.com/Ninjacornix/reo/releases";
    const long SetupSpace = 10L * 1024 * 1024 * 1024;
    // The game's Vulkan loader: Windows' system driver, MoltenVK on macOS, the Vulkan loader on Linux.
    bool VulkanInstalled() {
        if (OperatingSystem.IsWindows()) // a real device check once the background probe finishes
            return VulkanProbe.Cached?.Usable ??
                   File.Exists(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System),
                                            "vulkan-1.dll"));
        if (OperatingSystem.IsMacOS())
            return (PlatformPaths.NativeRecord(root)?.GetValueOrDefault("driver") is { } driver && File.Exists(driver)) ||
                   new[] { Path.Combine(AppContext.BaseDirectory, "native", "libMoltenVK.dylib"),
                           "/opt/homebrew/lib/libMoltenVK.dylib", "/usr/local/lib/libMoltenVK.dylib" }.Any(File.Exists);
        return new[] { "/usr/lib/x86_64-linux-gnu/libvulkan.so.1", "/usr/lib64/libvulkan.so.1", "/usr/lib/libvulkan.so.1",
                       "/usr/lib/aarch64-linux-gnu/libvulkan.so.1" }.Any(File.Exists);
    }
    static long FreeSpace() {
        try {
            return new DriveInfo(Path.GetPathRoot(Settings.Home)!).AvailableFreeSpace;
        } catch (Exception error) when (error is IOException or ArgumentException or
                                            UnauthorizedAccessException) {
            return -1;
        }
    }
    static string Gigabytes(long bytes) => (bytes / (1024.0 * 1024 * 1024)).ToString("0.#") + " GB";
    string[] graphicsCards = Array.Empty<string>();
    void RefreshReadyCheck() {
        bool packaged = AppLayout.Packaged(root);
        bool kit = LocalBuildKit ? LocalGameBuild.Available(root, settings.Game.Id) : File.Exists(settings.GetExe());
        bool built = File.Exists(settings.GetExe());
        bool vulkan = VulkanInstalled();
        long free = FreeSpace();
        bool roomy = built || free < 0 || free >= SetupSpace;
        RefreshNextStep(packaged, kit, built, vulkan, roomy);
    }
    static string DriverPage(IEnumerable<string> cards) {
        string all = string.Join(" ", cards);
        return all.Contains("NVIDIA", StringComparison.OrdinalIgnoreCase)
                   ? "https://www.nvidia.com/en-us/drivers/"
               : all.Contains("AMD", StringComparison.OrdinalIgnoreCase) ||
                       all.Contains("Radeon", StringComparison.OrdinalIgnoreCase)
                   ? "https://www.amd.com/en/support/download/drivers.html"
               : all.Contains("Intel", StringComparison.OrdinalIgnoreCase)
                   ? "https://www.intel.com/content/www/us/en/support/detect.html"
               : OperatingSystem.IsWindows() ? "ms-settings:windowsupdate"
               : OperatingSystem.IsMacOS() ? "x-apple.systempreferences:com.apple.Software-Update-Settings.extension"
               : "https://vulkan.lunarg.com/";
    }
    void OpenExternal(string target) {
        try {
            Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });
        } catch (System.ComponentModel.Win32Exception) {
            Status.Text = "Could not open " + target;
        }
    }
    enum NextAction { None, Releases, Setup, ChooseIso, Build, Driver, TryGpu, TrySoftware }
    NextAction nextAction;
    string readinessStatus = "";
    readonly Dictionary<string, DiscCheck> readinessDiscChecks = new();
    (string title, string detail, NextAction action) NextStepFor(string edition, bool packaged, bool kit, bool built, bool vulkan, bool roomy) {
        string iso = settings.GetGameSource(edition);
        var known = discCheck?.Matches(iso, edition) == true ? discCheck : readinessDiscChecks.GetValueOrDefault(edition);
        if (known?.Matches(iso, edition) != true) known = null;
        // Ready to play; on Windows without a Vulkan device the game uses software rendering (#130).
        var ready = vulkan ? ("", "", NextAction.None)
                    : VulkanProbe.Cached is { LoaderPresent: true, Usable: false } probe
                        ? settings.SoftwareRendering
                            ? ("Very slow mode", "Software rendering is enabled. You can retry Vulkan with the game renderer.", NextAction.TryGpu)
                            : ("Vulkan check failed", probe.Reason + ". Play will try Vulkan anyway. If startup fails, update your driver or use software rendering.", NextAction.TrySoftware)
                    : !settings.SoftwareRendering
                        ? ("No Vulkan graphics driver",
                           "The game needs a Vulkan graphics driver to run at playable speed, and none was found. " +
                               "Install one from your graphics card maker. Without it, the processor can draw " +
                               "the game, but only at a small fraction of normal speed.",
                           NextAction.TrySoftware)
                        : ("Very slow mode",
                           "No Vulkan graphics driver was found, so the processor draws the game at a small " +
                               "fraction of normal speed. Install a Vulkan driver to play normally.",
                           NextAction.Driver);
        return
            !Playable(edition) ? ("", "", NextAction.None)
            : importCancellation != null
                ? ("Setting up the game", "Progress is shown below. This happens only once.", NextAction.None)
            : !kit && packaged
                ? ("This download is incomplete",
                   "Extract the complete release ZIP into a new folder, then open the launcher from there.",
                   NextAction.Releases)
            : !kit ? ("No game build found",
                      "Build reo_recomp in this checkout, or choose Use existing build in Game files.",
                      NextAction.Setup)
            : !built && LocalBuildKit && LocalGameBuild.DataFolderProblem(Settings.Home) is { } tooDeep
                ? ("Choose a shorter folder", tooDeep, NextAction.Setup)
            : !vulkan && !OperatingSystem.IsWindows() ? ("Update your graphics driver",
                         "The game needs a Vulkan graphics driver. Install the latest driver from your graphics card maker.",
                         NextAction.Driver)
            : !File.Exists(iso)
                ? ("Choose your game source",
                   settings.UsesGamePak(edition) ? "Select a complete game PAK exported by this launcher." : "Select your own game ISO. " + DiscValidation.RequiredFor(edition),
                   NextAction.ChooseIso)
            : DiscImport.Ready(settings, edition) && built ? ready
            : known == null
                ? ("Checking your game source...", "This takes a few seconds.", NextAction.None)
            : !known.Ok ? ("This game source can't be used", known.Message, NextAction.ChooseIso)
            : !DiscImport.Ready(settings, edition) || !built
                ? ("Build the game",
                   "One-time setup: imports your disc and compiles the game. It downloads build tools " +
                       "(about 173 MB) and can take a while." +
                       (roomy ? "" : " Free up disk space first: about 10 GB is needed."),
                   NextAction.Build)
                : ready;
    }
    static string NextStepActionLabel(NextAction action, bool invalidDisc, bool gamePak = false) => action switch {
        NextAction.Releases => "Open downloads", NextAction.Setup => "Game files",
        NextAction.ChooseIso => gamePak ? (invalidDisc ? "Choose another PAK" : "Choose PAK") : (invalidDisc ? "Choose another ISO" : "Choose ISO"),
        NextAction.Build => "Build game", NextAction.TryGpu => "Try Vulkan", NextAction.TrySoftware => "Use software (very slow)", _ => "Get driver"
    };
    void RefreshNextStep(bool packaged, bool kit, bool built, bool vulkan, bool roomy) {
        if (discCheck != null) readinessDiscChecks[discCheck.Game] = discCheck;
        var (title, detail, action) = NextStepFor(settings.Game.Id, packaged, kit, built, vulkan, roomy);
        nextAction = action;
        NextStep.Visibility = title.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        NextStepTitle.Text = title;
        NextStepDetail.Text = detail;
        NextStepButton.Visibility = action == NextAction.None ? Visibility.Collapsed : Visibility.Visible;
        NextStepButton.Content = NextStepActionLabel(action, discCheck?.Ok == false && discCheck.Matches(settings.GetGameSource(), settings.Game.Id), settings.UsesGamePak());
        NextStepButton.IsEnabled = !updating && !game.Running && !launching && !backingUp;
        // The inactive edition's hidden notice measures the same header slot.
        // Ready/setup switches therefore never insert/remove space above cases.
        string other = settings.Game.Id == "file1" ? "file2" : "file1";
        bool otherBuilt = File.Exists(settings.GetExe(other));
        bool otherKit = LocalBuildKit ? LocalGameBuild.Available(root, other) : otherBuilt;
        long otherFree = FreeSpace();
        var otherState = NextStepFor(other, packaged, otherKit, otherBuilt, vulkan,
            otherBuilt || otherFree < 0 || otherFree >= SetupSpace);
        NextStepMeasure.Visibility = otherState.title.Length == 0 ? Visibility.Collapsed : Visibility.Hidden;
        NextStepMeasureTitle.Text = otherState.title;
        NextStepMeasureDetail.Text = otherState.detail;
        NextStepMeasureButton.Visibility = otherState.action == NextAction.None ? Visibility.Collapsed : Visibility.Visible;
        NextStepMeasureButton.Content = NextStepActionLabel(otherState.action,
            readinessDiscChecks.GetValueOrDefault(other) is { Ok: false } otherCheck && otherCheck.Matches(settings.GetGameSource(other), other), settings.UsesGamePak(other));
        // The footer reflects readiness instead of a bare "Ready" while setup is unfinished.
        string summary = !Playable(settings.Game.Id) ? "Not available yet"
                         : title.Length == 0 ? "Ready to play" : "Next step: " + title;
        if (Status.Text == "Ready" || Status.Text == readinessStatus)
            Status.Text = summary;
        readinessStatus = summary;
        UpdateStatusLine();
    }
    // Nothing needs saying for "ready", and a pending next step already has its own panel.
    // Messages and progress still appear as a status toast.
    static bool QuietStatus(string text) =>
        text is "" or "Ready" or "Ready to play" || text.StartsWith("Next step: ", StringComparison.Ordinal);
    void UpdateStatusLine() {
        if (QuietStatus(Status.Text)) HideStatusToast();
    }
    async void NextStepClicked(object? sender, RoutedEventArgs e) {
        switch (nextAction) {
        case NextAction.Releases:
            Process.Start(new ProcessStartInfo(ReleasesUrl) { UseShellExecute = true });
            break;
        case NextAction.Setup:
            ShowPage("Setup");
            break;
        case NextAction.ChooseIso:
            ChooseIso();
            break;
        case NextAction.Build:
            await ImportSelectedDisc();
            break;
        case NextAction.Driver:
            OpenExternal(DriverPage(graphicsCards));
            break;
        case NextAction.TryGpu:
        case NextAction.TrySoftware:
            settings.SoftwareRendering = nextAction == NextAction.TrySoftware;
            try { settings.Save(); } catch (IOException error) { Status.Text = error.Message; }
            RefreshReadyCheck();
            break;
        }
    }
    async Task DetectGraphicsCard() {
        if (args.Contains("--public-preview") || !OperatingSystem.IsWindows())
            return; // published screenshots do not show this PC's hardware
        try {
            var start = new ProcessStartInfo(
                "powershell.exe") { UseShellExecute = false, CreateNoWindow = true,
                                    RedirectStandardOutput = true, RedirectStandardError = true };
            foreach (string arg in new[] {
                         "-NoProfile", "-NonInteractive", "-Command",
                         "@(Get-CimInstance Win32_VideoController -ErrorAction Stop | " +
                             "ForEach-Object { $_.Name }) | ConvertTo-Json -Compress"
                     })
                start.ArgumentList.Add(arg);
            using var process =
                Process.Start(start) ?? throw new IOException("Cannot query graphics card.");
            var output = process.StandardOutput.ReadToEndAsync();
            var errors = process.StandardError.ReadToEndAsync();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(8));
            try {
                await process.WaitForExitAsync(timeout.Token);
            } catch (OperationCanceledException) {
                if (!process.HasExited)
                    process.Kill();
                throw;
            }
            using var json = JsonDocument.Parse(await output);
            string[] names = json.RootElement.ValueKind == JsonValueKind.Array
                                 ? json.RootElement.EnumerateArray()
                                       .Select(x => x.GetString() ?? "")
                                       .Where(x => x.Length > 0)
                                       .ToArray()
                                 : new[] { json.RootElement.GetString() ?? "" };
            if (process.ExitCode != 0 || !names.Any(x => x.Length > 0))
                throw new IOException(await errors);
            graphicsCards = names.Where(x => x.Length > 0).ToArray();
            RefreshReadyCheck();
        } catch (Exception error)
            when (error is IOException or JsonException or System.ComponentModel.Win32Exception or
                      OperationCanceledException) {
            graphicsCards = Array.Empty<string>();
        }
    }
}
