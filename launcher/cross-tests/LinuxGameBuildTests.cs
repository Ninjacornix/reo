namespace Outbreak.Launcher;

internal static class LinuxGameBuildTests {
    internal static void Run(Action<bool,string> check) {
        var step = LinuxGameBuild.Progress("[123/2263] Building CXX object recomp/sub_00100000.cpp.o");
        check(step is { Completed: 123, Total: 2263, Stage: "Compiling the game" }, "Linux build: ninja steps report counted progress");
        check(LinuxGameBuild.Progress("+ cmake -S /src -B /build")?.Stage == "Configuring the build", "Linux build: cmake runs report a stage");
        check(LinuxGameBuild.Progress("+ python3 tools/vu_whole_aot/generate.py")?.Stage == "Rebuilding vector programs", "Linux build: VU generation reports a stage");
        check(LinuxGameBuild.Progress("[CD-ASYNC] read lsn=1") == null && LinuxGameBuild.Progress("warning: x") == null, "Linux build: other output is not progress");
        string root = Path.Combine(Path.GetTempPath(), "reo-linux-build-" + Guid.NewGuid().ToString("N"));
        try {
            check(!LinuxGameBuild.Available(root, "file1"), "Linux build: unavailable without tools/linux/build.py");
            Directory.CreateDirectory(Path.Combine(root, "tools", "linux"));
            File.WriteAllText(LinuxGameBuild.Script(root), "");
            check(LinuxGameBuild.Available(root, "file1") == OperatingSystem.IsLinux(), "Linux build: File #1 builds from a Linux checkout");
            check(!LinuxGameBuild.Available(root, "file2"), "Linux build: File #2 has no Linux build script yet");
        } finally { Directory.Delete(root, true); }
    }
}
