#include "linux_input.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <map>
#include <mutex>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>

namespace reo::linux_input {
namespace {
std::mutex mutex;
std::array<DualShock2State, 2> controllers{};
DualShock2State keyboard{};
bool focused = false, keyboardEnabled = true;
std::atomic<uint32_t> motors{0};
constexpr float triggerThreshold = .12f;
constexpr PS2Button pressureButtons[12] = {PS2_RIGHT,    PS2_LEFT,   PS2_UP,    PS2_DOWN,
                                           PS2_TRIANGLE, PS2_CIRCLE, PS2_CROSS, PS2_SQUARE,
                                           PS2_L1,       PS2_R1,     PS2_L2,    PS2_R2};
constexpr int pressureBits[12] = {5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};
struct Binding {
    int button;
    PS2Button bit;
};
constexpr Binding bindings[] = {
    {GLFW_GAMEPAD_BUTTON_BACK, PS2_SELECT},    {GLFW_GAMEPAD_BUTTON_LEFT_THUMB, PS2_L3},
    {GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, PS2_R3}, {GLFW_GAMEPAD_BUTTON_START, PS2_START},
    {GLFW_GAMEPAD_BUTTON_DPAD_UP, PS2_UP},     {GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, PS2_RIGHT},
    {GLFW_GAMEPAD_BUTTON_DPAD_DOWN, PS2_DOWN}, {GLFW_GAMEPAD_BUTTON_DPAD_LEFT, PS2_LEFT},
    {GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, PS2_L1}, {GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, PS2_R1},
    {GLFW_GAMEPAD_BUTTON_Y, PS2_TRIANGLE},     {GLFW_GAMEPAD_BUTTON_B, PS2_CIRCLE},
    {GLFW_GAMEPAD_BUTTON_A, PS2_CROSS},        {GLFW_GAMEPAD_BUTTON_X, PS2_SQUARE},
};

// Linux counterparts of the REO_MACOS_* overrides, with GLFW key codes. A malformed value is
// ignored as a whole. Key codes below GLFW_KEY_SPACE leave a button unbound.
struct Configuration {
    // The Windows and macOS default keys, indexed by PS2 button bit.
    std::array<int, 16> key{GLFW_KEY_BACKSPACE, GLFW_KEY_Z, GLFW_KEY_X,     GLFW_KEY_ENTER,
                            GLFW_KEY_W,         GLFW_KEY_D, GLFW_KEY_S,     GLFW_KEY_A,
                            GLFW_KEY_3,         GLFW_KEY_4, GLFW_KEY_1,     GLFW_KEY_2,
                            GLFW_KEY_R,         GLFW_KEY_E, GLFW_KEY_SPACE, GLFW_KEY_Q};
    // For each PS2 button bit, the source bit that presses it; 16 leaves it unmapped.
    std::array<int, 16> mapping{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    // Right stick up, down, left, right.
    std::array<int, 4> camera{GLFW_KEY_UP, GLFW_KEY_DOWN, GLFW_KEY_LEFT, GLFW_KEY_RIGHT};
    // The PS2 button bit pressed by the left, right and middle mouse buttons; 16 leaves one unmapped.
    std::array<int, 3> mouse{16, 16, 16};
    bool swapSticks = false, invertRightY = false;
    float deadzone = .15f;
    int device = -1; // -1 auto, -2 keyboard, otherwise gamepad index.
    bool rumble = true;
    // The modern camera walks relative to the view, which needs the left stick: the movement keys
    // drive it instead of the D-pad, as the Windows launcher does (InputMapping.cs).
    bool analogMovement = false;
    bool operator==(const Configuration&) const = default;
    // Applies the values that lookup finds and keeps the others.
    template <typename Lookup> void apply(Lookup lookup) {
        auto parse = [&lookup](const char* name, auto& result, int maximum) {
            const char* value = lookup(name);
            if (!value)
                return;
            auto parsed = result;
            for (unsigned i = 0; i < parsed.size(); ++i) {
                char* end = nullptr;
                long number = std::strtol(value, &end, 10);
                if (end == value || number < 0 || number > maximum ||
                    (i + 1 < parsed.size() ? *end != ',' : *end != 0))
                    return;
                parsed[i] = int(number);
                value = end + (i + 1 < parsed.size());
            }
            result = parsed;
        };
        parse("REO_LINUX_KEYS", key, GLFW_KEY_LAST);
        parse("REO_LINUX_CAMERA_KEYS", camera, GLFW_KEY_LAST);
        parse("REO_LINUX_MOUSE_BUTTONS", mouse, 16);
        if (const char* value = lookup("REO_LINUX_SWAP_STICKS"))
            swapSticks = *value == '1';
        if (const char* value = lookup("REO_LINUX_INVERT_RIGHT_Y"))
            invertRightY = *value == '1';
        parse("REO_LINUX_PAD_MAPPING", mapping, 16);
        if (const char* value = lookup("REO_LINUX_DEADZONE"))
            deadzone = std::clamp(std::atoi(value), 0, 30) / 100.0f;
        if (const char* value = lookup("REO_LINUX_INPUT_DEVICE")) {
            if (std::strcmp(value, "keyboard") == 0)
                device = -2;
            else if (std::strcmp(value, "auto") == 0)
                device = -1;
            else
                device = std::clamp(std::atoi(value), 0, 3);
        }
        if (const char* value = lookup("REO_LINUX_RUMBLE"))
            rumble = *value != '0';
    }
};
// Window thread only, like everything that reads it.
Configuration& config() {
    static Configuration value = [] {
        Configuration launch;
        launch.apply([](const char* name) { return std::getenv(name); });
        const char* native = std::getenv("REO_NATIVE_ROOM_CAMERA");
        const char* mod = std::getenv("REO_CAMERA_MOD");
        launch.analogMovement =
            native && mod && !std::strcmp(native, "1") && !std::strcmp(mod, "tps");
        return launch;
    }();
    return value;
}

template <size_t N> std::string join(const std::array<int, N>& values) {
    std::string text;
    for (size_t i = 0; i < N; ++i)
        text += (i ? "," : "") + std::to_string(values[i]);
    return text;
}

void logConfiguration() {
    const auto& c = config();
    std::fprintf(stderr,
                 "[INPUT-LINUX] keys=%s camera=%s mouse=%s mapping=%s deadzone=%d swapSticks=%d "
                 "invertRightY=%d device=%d rumble=%d\n",
                 join(c.key).c_str(), join(c.camera).c_str(), join(c.mouse).c_str(),
                 join(c.mapping).c_str(), int(std::lround(c.deadzone * 100)), int(c.swapSticks),
                 int(c.invertRightY), c.device, int(c.rumble));
}

// The launcher replaces its live settings file when a control changes. After the audio and subtitle
// lines it holds the same REO_LINUX_* values as the environment, one NAME=value per line.
void reloadConfiguration() {
    using Clock = std::chrono::steady_clock;
    static const char* const path = std::getenv("REO_MACOS_LIVE_SETTINGS");
    static Clock::time_point next{};
    const auto now = Clock::now();
    if (!path || now < next)
        return;
    next = now + std::chrono::milliseconds(250);
    std::ifstream file(path);
    std::map<std::string, std::string> values;
    for (std::string line; std::getline(file, line);)
        if (const auto equals = line.find('='); equals != std::string::npos)
            values[line.substr(0, equals)] = line.substr(equals + 1);
    Configuration updated = config();
    updated.apply([&values](const char* name) {
        const auto found = values.find(name);
        return found == values.end() ? nullptr : found->second.c_str();
    });
    if (updated == config())
        return;
    config() = updated;
    logConfiguration();
}

DualShock2State remap(const DualShock2State& source) {
    auto target = source;
    target.buttons = 0xffff;
    for (int i = 0; i < 16; ++i)
        if (config().mapping[i] < 16 && !(source.buttons & (1u << config().mapping[i])))
            target.buttons &= ~(1u << i);
    for (int i = 0; i < 12; ++i) {
        const int sourceBit = config().mapping[pressureBits[i]];
        target.pressure[i] = (target.buttons & (1u << pressureBits[i])) ? 0 : 255;
        for (int j = 0; j < 12; ++j)
            if (pressureBits[j] == sourceBit)
                target.pressure[i] = source.pressure[j];
    }
    if (config().swapSticks) {
        std::swap(target.left_x, target.right_x);
        std::swap(target.left_y, target.right_y);
    }
    if (config().invertRightY)
        target.right_y = target.right_y == 128 ? 128 : uint8_t(255 - target.right_y);
    return target;
}

uint8_t axis(float value) {
    // Preserve exact neutral 128 and endpoints 0/255.
    if (std::abs(value) <= config().deadzone)
        return 128;
    return static_cast<uint8_t>(
        std::clamp(std::lround(128.0f + value * (value < 0 ? 128.0f : 127.0f)), 0l, 255l));
}

uint8_t level(float value) {
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255));
}

void digitalPressure(DualShock2State& pad, unsigned count) {
    for (unsigned i = 0; i < count; ++i)
        pad.pressure[i] = (pad.buttons & pressureButtons[i]) ? 0 : 255;
}

DualShock2State gamepad(const GLFWgamepadstate& state) {
    DualShock2State pad;
    pad.reset();
    for (const auto& binding : bindings)
        if (state.buttons[binding.button] == GLFW_PRESS)
            pad.buttons &= ~binding.bit;
    // GLFW triggers rest at -1 and reach +1 when fully pulled.
    const float left = (state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.0f) * 0.5f;
    const float right = (state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.0f) * 0.5f;
    if (left > triggerThreshold)
        pad.buttons &= ~PS2_L2;
    if (right > triggerThreshold)
        pad.buttons &= ~PS2_R2;
    digitalPressure(pad, 10);
    pad.pressure[10] = level(left);
    pad.pressure[11] = level(right);
    // GLFW gamepad Y axes are positive downward, as the PS2 expects.
    pad.left_x = axis(state.axes[GLFW_GAMEPAD_AXIS_LEFT_X]);
    pad.left_y = axis(state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]);
    pad.right_x = axis(state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X]);
    pad.right_y = axis(state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]);
    return remap(pad);
}

// Mouse look for the modern camera: the Linux side of ps2HostSetMouseLook and its companions,
// which are implemented for Windows in PS2Recomp's Win32ModalRender.cpp. The game thread requests
// it and takes the motion; every GLFW call stays on the window thread.
class MouseLook {
  public:
    std::atomic<bool> requested{false}, captured{false};
    std::atomic<int> dx{0}, dy{0}, wheel{0};
    std::atomic<unsigned> buttons{0};

    void update(GLFWwindow* window, bool active) {
        if (!window || !requested.load())
            return;
        if (!scrollInstalled) {
            // Keep raylib's own callbacks working.
            previousScroll = glfwSetScrollCallback(window, scrolled);
            previousEnter = glfwSetCursorEnterCallback(window, entered);
            scrollInstalled = true;
        }
        unsigned held = 0;
        for (int i = 0; i < 3; ++i)
            if (active && glfwGetMouseButton(window, i) == GLFW_PRESS)
                held |= 1u << i;
        // C captures or frees the cursor, and a click in the window captures it. That click stays
        // out of the game until it is released.
        const bool c = active && glfwGetKey(window, GLFW_KEY_C) == GLFW_PRESS;
        const bool toggled = c && !cWasDown;
        if (captured && !active) {
            // GLFW releases its grab itself when it handles FocusOut, but only while the cursor mode
            // is still disabled. Changing the mode now would leave the pointer grabbed.
            captured = false;
            restoreCursor = true;
        } else if (active && (restoreCursor || (captured && toggled))) {
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
            captured = restoreCursor = false;
        } else if (!captured &&
                   (toggled ||
                    ((held & ~lastHeld) && glfwGetWindowAttrib(window, GLFW_HOVERED)))) {
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
            if (glfwRawMouseMotionSupported())
                glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
            glfwGetCursorPos(window, &lastX, &lastY);
            dx = dy = wheel = 0;
            replaced = false;
            swallowed = held;
            captured = true;
        }
        cWasDown = c;
        lastHeld = held;
        swallowed &= held;
        buttons = captured ? held & ~swallowed : 0;
        if (!captured)
            return;
        if (replaced) {
            glfwGetCursorPos(window, &lastX, &lastY);
            replaced = false;
        }
        collect(window);
    }

  private:
    void collect(GLFWwindow* window) {
        double x = 0, y = 0;
        glfwGetCursorPos(window, &x, &y);
        // Keep the fraction, so slow motion is not lost.
        const int stepX = int(x - lastX), stepY = int(y - lastY);
        dx += stepX;
        dy += stepY;
        lastX += stepX;
        lastY += stepY;
    }
    static inline GLFWscrollfun previousScroll = nullptr;
    static inline GLFWcursorenterfun previousEnter = nullptr;
    bool replaced = false; // GLFW put another position in place of the accumulated motion.
    bool scrollInstalled = false, cWasDown = false, restoreCursor = false;
    unsigned lastHeld = 0, swallowed = 0;
    double lastX = 0, lastY = 0;
    static void scrolled(GLFWwindow* window, double x, double y);
    static void entered(GLFWwindow* window, int inside);
};
MouseLook mouseLook;
void MouseLook::scrolled(GLFWwindow* window, double x, double y) {
    // Windows reports 120 per wheel notch.
    if (mouseLook.captured)
        mouseLook.wheel += int(std::lround(y * 120));
    if (previousScroll)
        previousScroll(window, x, y);
}

// When the server reports that the pointer entered the window, GLFW replaces the position with the
// pointer's own, even in the disabled mode where it accumulates motion. The difference is not a
// movement and would throw the view thousands of counts away. This runs just before that.
void MouseLook::entered(GLFWwindow* window, int inside) {
    if (inside && mouseLook.captured && !mouseLook.replaced) {
        mouseLook.collect(window);
        mouseLook.replaced = true;
    }
    if (previousEnter)
        previousEnter(window, inside);
}

DualShock2State keyboardPad(GLFWwindow* window, bool enterReserved) {
    DualShock2State pad;
    pad.reset();
    auto down = [window, enterReserved](int key) {
        return key >= GLFW_KEY_SPACE && key <= GLFW_KEY_LAST &&
               !(enterReserved && key == GLFW_KEY_ENTER) && glfwGetKey(window, key) == GLFW_PRESS;
    };
    for (unsigned bit = 0; bit < 16; ++bit)
        if (down(config().key[bit]))
            pad.buttons &= ~(1u << bit);
    constexpr int mouseButtons[] = {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT,
                                    GLFW_MOUSE_BUTTON_MIDDLE};
    for (unsigned i = 0; i < 3; ++i)
        // With mouse look, the click that captures the cursor stays out of the game.
        if (config().mouse[i] < 16 &&
            (mouseLook.requested ? (mouseLook.buttons >> i & 1) != 0
                                 : glfwGetMouseButton(window, mouseButtons[i]) == GLFW_PRESS))
            pad.buttons &= ~(1u << config().mouse[i]);
    if (config().analogMovement) {
        const auto held = [&pad](PS2Button bit) { return !(pad.buttons & bit); };
        const auto stick = [](bool low, bool high) {
            return uint8_t(low == high ? 128 : low ? 0 : 255);
        };
        pad.left_x = stick(held(PS2_LEFT), held(PS2_RIGHT));
        pad.left_y = stick(held(PS2_UP), held(PS2_DOWN));
        pad.buttons |= PS2_LEFT | PS2_RIGHT | PS2_UP | PS2_DOWN;
    }
    const auto& camera = config().camera;
    pad.right_x = down(camera[2]) ? 0 : down(camera[3]) ? 255 : 128;
    pad.right_y = down(camera[0]) ? 0 : down(camera[1]) ? 255 : 128;
    digitalPressure(pad, 12);
    return pad;
}

std::string firstLine(const std::string& path) {
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    return line;
}

// The GUID GLFW gives an evdev joystick (linux_joystick.c, SDL 2.0.5+ layout), rebuilt from the
// node's sysfs entry: GLFW does not expose the path of the node it reads.
std::string sysfsGuid(const std::string& device, const std::string& name) {
    auto id = [&device](const char* field) {
        return unsigned(std::strtoul(firstLine(device + "/id/" + field).c_str(), nullptr, 16));
    };
    const unsigned bus = id("bustype"), vendor = id("vendor"), product = id("product"),
                   version = id("version");
    char guid[33];
    if (vendor && product && version) {
        std::snprintf(guid, sizeof(guid), "%02x%02x0000%02x%02x0000%02x%02x0000%02x%02x0000",
                      bus & 0xff, bus >> 8, vendor & 0xff, vendor >> 8, product & 0xff,
                      product >> 8, version & 0xff, version >> 8);
        return guid;
    }
    // Without an id GLFW puts the first 11 bytes of the name after the bus.
    char* out = guid + std::snprintf(guid, sizeof(guid), "%02x%02x0000", bus & 0xff, bus >> 8);
    for (size_t i = 0; i < 11; ++i)
        out += std::snprintf(out, 3, "%02x", i < name.size() ? unsigned(uint8_t(name[i])) : 0u);
    std::snprintf(out, 3, "00");
    return guid;
}

// The evdev node of GLFW joystick jid: the one with the same GUID and name. Identical pads are
// told apart by rank, in the order GLFW enumerates /dev/input at startup.
std::string evdevNode(int jid) {
    const char* guid = glfwGetJoystickGUID(jid);
    const char* name = glfwGetJoystickName(jid);
    if (!guid || !name)
        return {};
    int rank = 0;
    for (int other = GLFW_JOYSTICK_1; other < jid; ++other) {
        const char* otherGuid = glfwGetJoystickGUID(other);
        const char* otherName = glfwGetJoystickName(other);
        rank += otherGuid && otherName && !std::strcmp(otherGuid, guid) &&
                !std::strcmp(otherName, name);
    }
    DIR* dir = opendir("/dev/input");
    if (!dir)
        return {};
    std::string node;
    while (const dirent* entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "event", 5) != 0)
            continue;
        const std::string device = std::string("/sys/class/input/") + entry->d_name + "/device";
        const std::string deviceName = firstLine(device + "/name");
        if (deviceName == name && sysfsGuid(device, deviceName) == guid && rank-- == 0) {
            node = std::string("/dev/input/") + entry->d_name;
            break;
        }
    }
    closedir(dir);
    return node;
}

// Plays the game's motors on the evdev node of the port 0 gamepad, as macOS does on its first
// controller. The effect is finite and refreshed while a motor runs, so a stalled window thread
// stops it. Window thread only.
class Rumble {
  public:
    void update(int jid, uint32_t value) {
        if (jid != joystick)
            select(jid);
        if (fd < 0 || (value == sent && (!value || Clock::now() - last < refresh)))
            return;
        if (!play(value)) {
            std::fprintf(stderr, "[INPUT-LINUX] rumble stopped on %s: %s\n", node.c_str(),
                         std::strerror(errno));
            release();
        }
    }

  private:
    using Clock = std::chrono::steady_clock;
    static constexpr auto refresh = std::chrono::milliseconds(100);
    static constexpr uint16_t lengthMs = 200;
    int joystick = -1, fd = -1;
    int16_t effect = -1;
    uint32_t sent = 0;
    Clock::time_point last{};
    std::string node;

    void release() {
        // Closing the node erases the effect, which stops it.
        if (fd >= 0)
            close(fd);
        fd = -1;
        effect = -1;
        sent = 0;
    }

    void select(int jid) {
        release();
        joystick = jid;
        if (jid < 0)
            return;
        const char* name = glfwGetJoystickName(jid);
        node = evdevNode(jid);
        const char* reason = nullptr;
        uint8_t ff[(FF_CNT + 7) / 8] = {};
        if (node.empty())
            reason = "no evdev node";
        else if ((fd = open(node.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC)) < 0)
            reason = std::strerror(errno);
        else if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff)), ff) < 0 ||
                 !(ff[FF_RUMBLE / 8] & (1 << FF_RUMBLE % 8))) {
            reason = "no FF_RUMBLE";
            release();
        }
        if (reason)
            std::fprintf(stderr, "[INPUT-LINUX] rumble unavailable for %s (%s): %s\n",
                         name ? name : "?", node.empty() ? "-" : node.c_str(), reason);
        else
            std::fprintf(stderr, "[INPUT-LINUX] rumble on %s (%s)\n", node.c_str(), name);
    }

    bool play(uint32_t value) {
        if (value && value != sent) {
            ff_effect upload{};
            upload.type = FF_RUMBLE;
            upload.id = effect;
            // The large motor is the strong one, the small motor the weak one.
            upload.u.rumble.strong_magnitude = uint16_t(value);
            upload.u.rumble.weak_magnitude = uint16_t(value >> 16);
            upload.replay.length = lengthMs;
            if (ioctl(fd, EVIOCSFF, &upload) < 0)
                return false;
            effect = upload.id;
        }
        if (effect >= 0) {
            input_event event{};
            event.type = EV_FF;
            event.code = uint16_t(effect);
            event.value = value != 0;
            if (write(fd, &event, sizeof(event)) != ssize_t(sizeof(event)))
                return false;
        }
        sent = value;
        last = Clock::now();
        return true;
    }
};

// Ctrl+Enter toggles fullscreen. Enter stays out of the game until it is released, even when Control
// is released first, as on Windows.
bool fullscreenChord(GLFWwindow* window) {
    static bool enterWasDown = false, reserved = false;
    const bool enter = glfwGetKey(window, GLFW_KEY_ENTER) == GLFW_PRESS;
    const bool control = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                         glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
    reserved = enter && (reserved || control);
    if (enter && !enterWasDown && control && reoLinuxToggleFullscreen)
        reoLinuxToggleFullscreen(window);
    enterWasDown = enter;
    return reserved;
}
} // namespace

void capture(void* glfwWindow) {
    static const bool logged = (logConfiguration(), true);
    (void)logged;
    reloadConfiguration();
    auto* window = static_cast<GLFWwindow*>(glfwWindow);
    const bool active = window && glfwGetWindowAttrib(window, GLFW_FOCUSED);
    const int device = config().device;
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads)
        pad.reset();
    std::array<int, 4> found{};
    unsigned count = 0, port = 0;
    int primary = -1;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
        GLFWgamepadstate state;
        if (!glfwJoystickIsGamepad(jid) || !glfwGetGamepadState(jid, &state))
            continue;
        const unsigned index = count++;
        if (index < found.size())
            found[index] = jid;
        if (device == -2 || (device >= 0 && index != unsigned(device)) || port >= pads.size())
            continue;
        if (port == 0)
            primary = jid;
        if (active)
            pads[port] = gamepad(state);
        ++port;
    }
    static Rumble rumble;
    rumble.update(config().rumble ? primary : -1,
                  active ? motors.load(std::memory_order_relaxed) : 0);
    {
        // Log gamepad visibility and focus changes so "connected but ignored" is diagnosable.
        static unsigned lastCount = ~0u;
        static int lastActive = -1;
        if (count != lastCount || int(active) != lastActive) {
            std::string names;
            for (unsigned i = 0; i < std::min<unsigned>(count, found.size()); ++i) {
                const char* name = glfwGetGamepadName(found[i]);
                names += std::string(i ? ", " : "") + (name ? name : "?");
            }
            std::fprintf(stderr, "[INPUT-LINUX] gamepads=%u focused=%d device=%d names=[%s]\n",
                         count, int(active), device, names.c_str());
            lastCount = count;
            lastActive = int(active);
        }
    }
    mouseLook.update(window, active);
    DualShock2State keyPad;
    keyPad.reset();
    if (active)
        keyPad = keyboardPad(window, fullscreenChord(window));
    std::lock_guard lock(mutex);
    controllers = pads;
    keyboard = keyPad;
    focused = active;
    keyboardEnabled = device < 0;
}

DualShock2State read(int port, bool includeKeyboard) {
    std::lock_guard lock(mutex);
    DualShock2State result;
    result.reset();
    if (!focused)
        return result;
    result = controllers[port & 1];
    if ((port & 1) == 0 && includeKeyboard && keyboardEnabled) {
        result.buttons &= keyboard.buttons;
        for (unsigned i = 0; i < 12; ++i)
            result.pressure[i] = std::max(result.pressure[i], keyboard.pressure[i]);
        if (keyboard.left_x != 128)
            result.left_x = keyboard.left_x;
        if (keyboard.left_y != 128)
            result.left_y = keyboard.left_y;
        if (keyboard.right_x != 128)
            result.right_x = keyboard.right_x;
        if (keyboard.right_y != 128)
            result.right_y = keyboard.right_y;
    }
    return result;
}

void rumble(uint32_t value) {
    motors.store(value, std::memory_order_relaxed);
}
} // namespace reo::linux_input

void reoLinuxInputCapture(void* glfwWindow) {
    reo::linux_input::capture(glfwWindow);
}

void ps2HostSetMouseLook(bool enabled) {
    reo::linux_input::mouseLook.requested = enabled;
}
bool ps2HostTakeMouseDelta(int* dx, int* dy, int* wheel) {
    auto& look = reo::linux_input::mouseLook;
    // The camera asks 30 times per second while it runs. Drop the motion made during a menu, a door
    // or a cutscene, which would otherwise turn the view at once afterwards.
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (now - last > std::chrono::milliseconds(250))
        look.dx = look.dy = look.wheel = 0;
    last = now;
    *dx = look.dx.exchange(0);
    *dy = look.dy.exchange(0);
    *wheel = look.wheel.exchange(0);
    return look.captured;
}
unsigned ps2HostMouseButtons() {
    return reo::linux_input::mouseLook.buttons;
}
