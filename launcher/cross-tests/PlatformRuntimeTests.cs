using Outbreak.Launcher;
using System.Diagnostics;

static class PlatformRuntimeTests {
    internal static void Run(Action<bool, string> check) {
        using var controller = new Controller(
            _ => null, (_, _, _) => {}, () => null, () => Environment.TickCount64);
        var defaults = new Settings();
        controller.Configure(defaults);
        var linux = new ProcessStartInfo();
        PlatformRuntime.ConfigureInput(linux, "REO_LINUX_", defaults, controller,
                                       PlatformRuntime.LinuxKey);
        check(linux.Environment["REO_LINUX_KEYS"] ==
                      "259,90,88,257,87,68,83,65,51,52,49,50,82,69,32,81" &&
                  linux.Environment["REO_LINUX_CAMERA_KEYS"] == "265,264,263,262",
              "Default launcher keys match the Linux runtime's default GLFW keys");
        check(linux.Environment["REO_LINUX_INPUT_DEVICE"] == "keyboard" &&
                  linux.Environment["REO_LINUX_RUMBLE"] == "1" &&
                  linux.Environment["REO_LINUX_PAD_MAPPING"] ==
                      "0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15",
              "Default Linux device, rumble and pad mapping");

        var custom = new Settings { InputDeviceId = "xbox:1", RumbleEnabled = false };
        InputMapping.BindKeyboard(custom.Keyboard, "Cross", 'J');
        InputMapping.BindKeyboard(custom.Keyboard, "Start", 0x74);
        InputMapping.BindKeyboard(custom.Keyboard, "Select", 0x67);
        InputMapping.BindKeyboard(custom.Keyboard, "L3", 160);
        InputMapping.BindKeyboard(custom.Keyboard, "Square", 0);
        InputMapping.BindKeyboard(custom.Keyboard, "CameraUp", 186);
        custom.Xbox.DeadZone = 20;
        custom.Xbox.SwapSticks = true;
        custom.Xbox.InvertRightY = true;
        custom.Xbox.Buttons["Cross"] = 0x2000;
        controller.Configure(custom);
        var changed = new ProcessStartInfo();
        PlatformRuntime.ConfigureInput(changed, "REO_LINUX_", custom, controller,
                                       PlatformRuntime.LinuxKey);
        check(
            changed.Environment["REO_LINUX_KEYS"] ==
                    "327,340,88,294,87,68,83,65,51,52,49,50,82,69,74,0" &&
                changed.Environment["REO_LINUX_CAMERA_KEYS"] == "59,264,263,262",
            "Rebound numpad, function, modifier, letter, punctuation and unbound keys reach Linux");
        check(changed.Environment["REO_LINUX_INPUT_DEVICE"] == "1" &&
                  changed.Environment["REO_LINUX_DEADZONE"] == "20" &&
                  changed.Environment["REO_LINUX_SWAP_STICKS"] == "1" &&
                  changed.Environment["REO_LINUX_INVERT_RIGHT_Y"] == "1" &&
                  changed.Environment["REO_LINUX_RUMBLE"] == "0" &&
                  changed.Environment["REO_LINUX_PAD_MAPPING"] ==
                      "0,1,2,3,4,5,6,7,8,9,10,11,12,13,13,15",
              "Selected pad, its profile, remapped Cross and disabled rumble reach Linux");
        string[] live = PlatformRuntime.LiveSettings(custom, controller, linux: true).Split('\n');
        check(live[0] == AudioLevels.From(custom).LaunchValue &&
                  live[1] == (custom.ShowSubtitles ? "1" : "0") &&
                  live[2..^1].Order().SequenceEqual(
                      changed.Environment.Where(v => v.Key.StartsWith("REO_LINUX_"))
                          .Select(v => v.Key + "=" + v.Value).Order()) &&
                  live[^1].Length == 0,
              "Live settings on Linux carry the same controls as a launch");
        check(PlatformRuntime.LiveSettings(custom, controller, linux: false) ==
                  live[0] + "\n" + live[1] + "\n",
              "Live settings elsewhere keep only audio and subtitles");
        bool rejected = false;
        try {
            PlatformRuntime.LinuxKey(255);
        } catch (IOException) {
            rejected = true;
        }
        check(rejected, "A key without a Linux mapping is refused");

        controller.Configure(defaults);
        var mac = new ProcessStartInfo();
        PlatformRuntime.ConfigureInput(mac, "REO_MACOS_", defaults, controller,
                                       PlatformRuntime.MacKey);
        check(mac.Environment["REO_MACOS_KEYS"] == "51,6,7,36,13,2,1,0,20,21,18,19,15,14,49,12" &&
                  mac.Environment["REO_MACOS_CAMERA_KEYS"] == "126,125,123,124" &&
                  mac.Environment["REO_MACOS_INPUT_DEVICE"] == "keyboard" &&
                  !mac.Environment.ContainsKey("REO_LINUX_KEYS"),
              "macOS keeps its own key codes and prefix");
    }
}
