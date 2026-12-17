using System.Runtime.InteropServices;

namespace Outbreak.Launcher.Desktop;

// Bug capture hotkey (issue #128): F12, or L3 + R3 together (Z + X on the
// default keyboard layout), saves a game screenshot and the session logs to
// <storage>/captures/<timestamp>/ while a game runs.
public partial class MainWindow {
    readonly DiagnosticCapture.Trigger captureTrigger = new();
    bool capturing;

    void PollCaptureHotkey(bool running) {
        if (!OperatingSystem.IsWindows()) return;
        bool foreground = false;
        if (running && game.Process is { } process) {
            GetWindowThreadProcessId(GetForegroundWindow(), out uint owner);
            foreground = owner == process.Id || owner == Environment.ProcessId;
        }
        bool key = foreground && (GetAsyncKeyState(DiagnosticCapture.HotkeyKey) & 0x8000) != 0;
        ushort buttons = running && controller.SessionEnabled ? controller.State.Buttons : (ushort)0;
        if (!captureTrigger.Pressed(key, buttons) || capturing || !running) return;
        _ = CaptureForReport();
    }

    async Task CaptureForReport() {
        capturing = true;
        try {
            var process = game.Process;
            string? logs = game.Logs;
            string summary = "Game: " + settings.Game.Name + Environment.NewLine +
                             "Launcher: " + typeof(MainWindow).Assembly.GetName().Version + Environment.NewLine +
                             "Input: " + controller.SelectedDevice.Name;
            var result = await Task.Run(() => DiagnosticCapture.Capture(process, logs, summary));
            MessageBeep(0);
            Status.Text = "Bug capture saved: " + result.Folder +
                          (result.Problem is { } problem ? " · " + problem : "");
        } catch (Exception error) when (error is IOException or UnauthorizedAccessException) {
            Status.Text = "Bug capture failed: " + error.Message;
        } finally {
            capturing = false;
        }
    }

    [DllImport("user32", EntryPoint = "GetForegroundWindow")]
    static extern nint GetForegroundWindow();
    [DllImport("user32", EntryPoint = "GetWindowThreadProcessId")]
    static extern uint GetWindowThreadProcessId(nint window, out uint process);
    [DllImport("user32", EntryPoint = "GetAsyncKeyState")]
    static extern short GetAsyncKeyState(int key);
    [DllImport("user32", EntryPoint = "MessageBeep")]
    static extern bool MessageBeep(uint type);
}
