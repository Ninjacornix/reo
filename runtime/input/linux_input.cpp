#include "linux_input.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace reo::linux_input {
namespace {
std::mutex mutex;
std::array<DualShock2State, 2> controllers{};
DualShock2State keyboard{};
bool focused = false;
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

// Linux counterparts of the REO_MACOS_* overrides, with GLFW key codes. A malformed variable
// is ignored as a whole. Key codes below GLFW_KEY_SPACE leave a button unbound.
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
    bool swapSticks = false, invertRightY = false;
    float deadzone = .15f;
    int device = -1; // -1 auto, -2 keyboard, otherwise gamepad index.
    Configuration() {
        auto parse = [](const char* name, auto& result, int maximum) {
            const char* value = std::getenv(name);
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
        if (const char* value = std::getenv("REO_LINUX_SWAP_STICKS"))
            swapSticks = *value == '1';
        if (const char* value = std::getenv("REO_LINUX_INVERT_RIGHT_Y"))
            invertRightY = *value == '1';
        parse("REO_LINUX_PAD_MAPPING", mapping, 16);
        if (const char* value = std::getenv("REO_LINUX_DEADZONE"))
            deadzone = std::clamp(std::atoi(value), 0, 30) / 100.0f;
        if (const char* value = std::getenv("REO_LINUX_INPUT_DEVICE")) {
            if (std::strcmp(value, "keyboard") == 0)
                device = -2;
            else if (std::strcmp(value, "auto") != 0)
                device = std::clamp(std::atoi(value), 0, 3);
        }
    }
};
const Configuration& config() {
    static const Configuration value;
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
                 "[INPUT-LINUX] keys=%s camera=%s mapping=%s deadzone=%d swapSticks=%d "
                 "invertRightY=%d device=%d\n",
                 join(c.key).c_str(), join(c.camera).c_str(), join(c.mapping).c_str(),
                 int(std::lround(c.deadzone * 100)), int(c.swapSticks), int(c.invertRightY),
                 c.device);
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

DualShock2State keyboardPad(GLFWwindow* window) {
    DualShock2State pad;
    pad.reset();
    auto down = [window](int key) {
        return key >= GLFW_KEY_SPACE && key <= GLFW_KEY_LAST &&
               glfwGetKey(window, key) == GLFW_PRESS;
    };
    for (unsigned bit = 0; bit < 16; ++bit)
        if (down(config().key[bit]))
            pad.buttons &= ~(1u << bit);
    const auto& camera = config().camera;
    pad.right_x = down(camera[2]) ? 0 : down(camera[3]) ? 255 : 128;
    pad.right_y = down(camera[0]) ? 0 : down(camera[1]) ? 255 : 128;
    digitalPressure(pad, 12);
    return pad;
}
} // namespace

void capture(void* glfwWindow) {
    static const bool logged = (logConfiguration(), true);
    (void)logged;
    auto* window = static_cast<GLFWwindow*>(glfwWindow);
    const bool active = window && glfwGetWindowAttrib(window, GLFW_FOCUSED);
    const int device = config().device;
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads)
        pad.reset();
    std::array<int, 4> found{};
    unsigned count = 0, port = 0;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
        GLFWgamepadstate state;
        if (!glfwJoystickIsGamepad(jid) || !glfwGetGamepadState(jid, &state))
            continue;
        const unsigned index = count++;
        if (index < found.size())
            found[index] = jid;
        if (!active || device == -2 || (device >= 0 && index != unsigned(device)) ||
            port >= pads.size())
            continue;
        pads[port++] = gamepad(state);
    }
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
    DualShock2State keyPad;
    keyPad.reset();
    if (active)
        keyPad = keyboardPad(window);
    std::lock_guard lock(mutex);
    controllers = pads;
    keyboard = keyPad;
    focused = active;
}

DualShock2State read(int port, bool includeKeyboard) {
    std::lock_guard lock(mutex);
    DualShock2State result;
    result.reset();
    if (!focused)
        return result;
    result = controllers[port & 1];
    if ((port & 1) == 0 && includeKeyboard && config().device < 0) {
        result.buttons &= keyboard.buttons;
        for (unsigned i = 0; i < 12; ++i)
            result.pressure[i] = std::max(result.pressure[i], keyboard.pressure[i]);
        if (keyboard.right_x != 128)
            result.right_x = keyboard.right_x;
        if (keyboard.right_y != 128)
            result.right_y = keyboard.right_y;
    }
    return result;
}
} // namespace reo::linux_input

void reoLinuxInputCapture(void* glfwWindow) {
    reo::linux_input::capture(glfwWindow);
}
