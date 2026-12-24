using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;

namespace Outbreak.Launcher;

static class LocalGameBuildTests {
    public static async Task Run(Action<bool, string> check) {
        string root = Path.Combine(Path.GetTempPath(),
                                   "reo-local-build-test-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path.Combine(root, "build-kit", "tools"));
        string cache = Path.Combine(root, "cache");
        string tool = Path.Combine(root, "build-kit", "tools", "fixture.bin");
        string elf = Path.Combine(root, "fixture.elf");
        File.WriteAllText(tool, "Synthetic test tool, not executed.");
        File.WriteAllText(elf, "Synthetic test input; no commercial game bytes.");
        string Sha(string p) =>
            Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p))).ToLowerInvariant();
        var kit = new LocalBuildKit(
            1, "synthetic-v1", LocalGameBuild.KitArchitecture, Sha(elf),
            new[] { new BuildKitFile("tools/fixture.bin", Sha(tool)) },
            new[] { new LocalBuildStep("Compile fixture", "tools/fixture.bin",
                                       new[] { "{output}", "--jobs", "{jobs}" }) },
            new[] { LocalGameBuild.ExecutableName() });
        string manifest = Path.Combine(root, "build-kit", LocalGameBuild.ManifestName);
        void WriteKit(LocalBuildKit value) =>
            File.WriteAllText(manifest, JsonSerializer.Serialize(value));
        WriteKit(kit);
        var disc = new ImportedDisc(root, elf, 1, new FileInfo(elf).Length, false);
        int calls = 0;
        Task<int> Runner(ProcessStartInfo start, CancellationToken cancel) {
            calls++;
            cancel.ThrowIfCancellationRequested();
            check(start.ArgumentList.Count == 3 && start.ArgumentList[1] == "--jobs" &&
                      int.TryParse(start.ArgumentList[2], out int workers) &&
                      workers is >= 1 and <= BuildResources.MaximumWorkers,
                  "native build receives bounded parallel worker count");
            // A synthetic minimal header tests admission, not native game execution.
            File.WriteAllBytes(Path.Combine(start.ArgumentList[0], LocalGameBuild.ExecutableName()),
                               NativeGameFixture.Executable());
            return Task.FromResult(0);
        }
        async Task<string> Build(Func<ProcessStartInfo, CancellationToken, Task<int>>? runner =
                                     null,
                                 CancellationToken cancel = default) =>
            await LocalGameBuild.EnsureVerified(root, disc, kit.ElfSha256, cancel: cancel,
                                                home: cache, runner: runner ?? Runner);
        try {
            const ulong gib = 1024UL * 1024 * 1024;
            check(BuildResources.Select(16, 16 * gib) == 15 &&
                      BuildResources.Select(4, 16 * gib) == 3,
                  "available CPU capacity is used within worker limit");
            check(BuildResources.Select(16, 3 * gib) == 4 && BuildResources.Select(16, gib) == 1,
                  "memory pressure limits parallel compilation");
            check(BuildResources.Select(128, 128 * gib) == BuildResources.MaximumWorkers,
                  "high-memory machines respect the maximum worker limit");
            check(BuildResources.LinuxAvailable(new[] { "MemTotal:       32768000 kB",
                                                        "MemAvailable:    8388608 kB" }) == 8 * gib &&
                      BuildResources.LinuxAvailable(new[] { "MemTotal: 32768000 kB" }) == null &&
                      BuildResources.LinuxAvailable(new[] { "MemAvailable: unknown" }) == null,
                  "Linux available memory is read from meminfo or reported as unknown");
            string image = await Build();
            check(File.Exists(image) && calls == 1, "local build creates verified cache");
            check(await Build() == image && calls == 1,
                  "valid cache does not invoke compiler again");
            File.AppendAllText(image, "tampered");
            _ = await Build();
            check(calls == 2, "modified game output is rebuilt");
            WriteKit(kit with { RuntimeAbi = "synthetic-v2" });
            string second = await Build();
            check(second != image && calls == 3, "runtime ABI change invalidates game cache");

            async Task<bool> Refused(LocalBuildKit value,
                                     Func<ProcessStartInfo, CancellationToken, Task<int>>? runner = null) {
                WriteKit(value);
                try { await Build(runner); } catch (IOException) { return true; }
                return false;
            }
            string foreign = LocalGameBuild.KitArchitecture == "linux-x64" ? "win-x64" : "linux-x64";
            check(await Refused(kit with { Architecture = foreign }) && calls == 3,
                  "a kit for another system is refused before running the build");
            check(await Refused(kit with { RuntimeAbi = "foreign-output" }, (start, _) => {
                      File.WriteAllBytes(Path.Combine(start.ArgumentList[0], LocalGameBuild.ExecutableName()),
                                         new byte[128]);
                      return Task.FromResult(0);
                  }) && !File.Exists(LocalGameBuild.TargetPath(root, home: cache)),
                  "an output that is not a native executable is not published");
            // Linux headers such as xt_mark.h and xt_MARK.h differ only in case.
            string upper = Path.Combine(root, "build-kit", "tools", "FIXTURE.bin");
            if (OperatingSystem.IsLinux())
                File.WriteAllText(upper, "Second synthetic file, not executed.");
            var casing = kit with { RuntimeAbi = "case-fixture", Files = new[] {
                kit.Files[0], new BuildKitFile("tools/FIXTURE.bin", Sha(upper)) } };
            check(await Refused(casing) != OperatingSystem.IsLinux(),
                  "file names differing only in case are distinct on Linux and duplicates elsewhere");
            calls = 3;

            WriteKit(kit with { RuntimeAbi = "failing-fixture" });
            bool failed = false;
            try {
                await Build((_, _) => Task.FromResult(7));
            } catch (IOException) {
                failed = true;
            }
            check(failed && !File.Exists(LocalGameBuild.TargetPath(root, home: cache)),
                  "failed compiler cannot publish ready game");

            WriteKit(kit with { RuntimeAbi = "cancel-fixture" });
            using var cancellation = new CancellationTokenSource();
            cancellation.Cancel();
            bool cancelled = false;
            try {
                await Build(cancel: cancellation.Token);
            } catch (OperationCanceledException) {
                cancelled = true;
            }
            check(cancelled && !File.Exists(LocalGameBuild.TargetPath(root, home: cache)),
                  "cancelled build cannot publish ready game");

            WriteKit(kit with { RuntimeAbi = "modified-tool-fixture" });
            File.AppendAllText(tool, "modified");
            bool toolRejected = false;
            try {
                await Build();
            } catch (IOException) {
                toolRejected = true;
            }
            check(toolRejected && calls == 3, "modified build tool is refused before execution");

            foreach (string bad in new[] { "../escape", "x/../../escape", "C:/escape", "x:escape",
                                           "x//y" }) {
                bool rejected = false;
                try {
                    _ = LocalGameBuild.Inside(root, bad);
                } catch (IOException) {
                    rejected = true;
                }
                check(rejected, "local build rejects path traversal");
            }
            bool wrongElf = false;
            try {
                await LocalGameBuild.Ensure(root, disc, home: cache, runner: Runner);
            } catch (IOException) {
                wrongElf = true;
            }
            check(wrongElf && calls == 3, "public build entry refuses synthetic unsupported ELF");

            if (OperatingSystem.IsWindows()) {
            check(LocalGameBuild.DataFolderProblem(@"D:\Outbreak\data") == null &&
                      LocalGameBuild.DataFolderProblem(@"D:\" + new string('x', 160)) is { } message &&
                      message.Contains("shorter"),
                  "Data folders too deep for Windows are reported before building");
            // A build folder Windows cannot start programs in is refused before any step runs.
            string tooDeep = Path.Combine(root, new string('d', 120), new string('e', 120));
            bool deepRefused = false;
            try {
                await LocalGameBuild.EnsureVerified(root, disc, Sha(elf), home: tooDeep, runner: Runner);
            } catch (IOException error) when (error.Message.Contains("too deep")) {
                deepRefused = true;
            }
            check(deepRefused && calls == 3 && !Directory.Exists(tooDeep),
                  "A too-deep build folder is refused before running the build");
            } else
                check(LocalGameBuild.DataFolderProblem("/" + new string('x', 200)) == null,
                      "The Windows path limit does not apply on other systems");

            // An update's build adopts the previous kit's objects; finished builds keep only those.
            string games = Path.Combine(root, "handoff", "file1");
            string older = Path.Combine(games, "older"), newer = Path.Combine(games, "newer");
            void Put(string path) {
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, "synthetic");
            }
            Put(Path.Combine(older, "work", "objects", "main0.obj"));
            Put(Path.Combine(older, "work", "project", "generated.cpp"));
            Put(Path.Combine(older, "ready", "reo_recomp.exe"));
            LocalGameBuild.AdoptPreviousObjects(newer, Path.Combine(newer, "work"));
            check(File.Exists(Path.Combine(newer, "work", "objects", "main0.obj")) &&
                      !Directory.Exists(Path.Combine(older, "work", "objects")),
                  "a new kit's build adopts the previous objects");
            Put(Path.Combine(newer, "work", "output", "reo_recomp.exe"));
            Put(Path.Combine(newer, "work", "project", "generated.cpp"));
            Put(Path.Combine(newer, "work", "precompiled-headers", "a.pch"));
            Put(Path.Combine(newer, "ready.previous-1", "reo_recomp.exe"));
            Put(Path.Combine(newer, "ready", "reo_recomp.exe"));
            long freed = LocalGameBuild.RemoveIntermediates(newer);
            check(freed > 0 && Directory.Exists(Path.Combine(newer, "work", "objects")) &&
                      File.Exists(Path.Combine(newer, "ready", "reo_recomp.exe")) &&
                      !Directory.Exists(Path.Combine(newer, "work", "output")) &&
                      !Directory.Exists(Path.Combine(newer, "work", "project")) &&
                      !Directory.Exists(Path.Combine(newer, "work", "precompiled-headers")) &&
                      !Directory.Exists(Path.Combine(newer, "ready.previous-1")) &&
                      !Directory.Exists(Path.Combine(older, "work")) &&
                      File.Exists(Path.Combine(older, "ready", "reo_recomp.exe")),
                  "cleanup keeps the object cache and finished builds, removes intermediates");

            // Remove game: only launcher-made folders; saves and tools only when asked.
            foreach (string parent in new[] { "remove-home", "portable Čakovec 測試", "file2 install" }) {
                string home = Path.Combine(root, parent);
                foreach (string folder in new[] { "local-games/file1/x", "imports/file1/y", "game-cache",
                                                  "memory-cards/default/file1/data", "toolchains/z",
                                                  "imports/file2/keep" })
                    Directory.CreateDirectory(Path.Combine(home, folder));
                string sharedCard = Path.Combine(home, "memory-cards", "shared", "data");
                string firstSave = Path.Combine(sharedCard, "BASLUS-20765NETBIO");
                string secondSave = Path.Combine(sharedCard, "BASLUS-20984NETBIO");
                Directory.CreateDirectory(firstSave); Directory.CreateDirectory(secondSave);
                File.WriteAllText(Path.Combine(firstSave, "data"), "first");
                File.WriteAllText(Path.Combine(secondSave, "data"), "second");
                var shared = new Settings { MemoryCard = sharedCard };
                var sharedTargets = GameRemoval.Targets(root, shared, "file1", true, false, home);
                check(sharedTargets.Any(t => t.Path == firstSave) && !sharedTargets.Any(t => t.Path == sharedCard || t.Path == secondSave),
                      "Game removal targets only its own title inside a shared card: " + parent);
                check(GameRemoval.Remove(sharedTargets).Count == 0 && File.ReadAllText(Path.Combine(secondSave, "data")) == "second" &&
                      Directory.Exists(sharedCard) && !Directory.Exists(firstSave),
                      "Removing File 1 preserves File 2's exact shared-card save data: " + parent);
                // Recreate the ordinary removal fixtures consumed above.
                Directory.CreateDirectory(Path.Combine(home, "local-games", "file1", "x"));
                Directory.CreateDirectory(Path.Combine(home, "imports", "file1", "y"));
                Directory.CreateDirectory(Path.Combine(home, "game-cache"));
                Directory.CreateDirectory(Path.Combine(home, "memory-cards", "default", "file1", "data"));
                var outside = new Settings { MemoryCardFile1 = Path.Combine(root, "my-own-card") };
                var plain = GameRemoval.Targets(root, outside, "file1", false, false, home);
                var everything = GameRemoval.Targets(root, outside, "file1", true, true, home);
                var expected = new HashSet<string>(new[] { "local-games/file1", "imports/file1", "game-cache" }
                    .Select(relative => Path.GetFullPath(Path.Combine(home, relative))),
                    StringComparer.OrdinalIgnoreCase);
                bool plainMatches = expected.SetEquals(plain.Select(t => Path.GetFullPath(t.Path)));
                expected.Add(Path.GetFullPath(Path.Combine(home, "toolchains")));
                check(plainMatches && expected.SetEquals(everything.Select(t => Path.GetFullPath(t.Path))),
                      "Remove game selects only this game's launcher folders: " + parent);
                check(GameRemoval.Remove(everything).Count == 0 &&
                          Directory.Exists(Path.Combine(home, "imports", "file2", "keep")) &&
                          !Directory.Exists(Path.Combine(home, "local-games", "file1")),
                      "Remove game deletes the selected folders and nothing else: " + parent);
            }
        } finally {
            // Only this test's newly created directory can be removed.
            if (Directory.Exists(root))
                Directory.Delete(root, recursive: true);
        }
    }
}
