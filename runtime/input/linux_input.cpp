#include "linux_input.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>

namespace reo::linux_input {
namespace {
std::mutex mutex;
std::array<DualShock2State, 2> controllers{};
DualShock2State keyboard{};
bool focused = false;
constexpr float deadzone = .15f;
constexpr float triggerThreshold = .12f;
// The Windows and macOS default keys, indexed by PS2 button bit.
constexpr int keys[16] = {GLFW_KEY_BACKSPACE, GLFW_KEY_Z, GLFW_KEY_X,     GLFW_KEY_ENTER,
                          GLFW_KEY_W,         GLFW_KEY_D, GLFW_KEY_S,     GLFW_KEY_A,
                          GLFW_KEY_3,         GLFW_KEY_4, GLFW_KEY_1,     GLFW_KEY_2,
                          GLFW_KEY_R,         GLFW_KEY_E, GLFW_KEY_SPACE, GLFW_KEY_Q};
constexpr PS2Button pressureButtons[12] = {PS2_RIGHT,    PS2_LEFT,   PS2_UP,    PS2_DOWN,
                                           PS2_TRIANGLE, PS2_CIRCLE, PS2_CROSS, PS2_SQUARE,
                                           PS2_L1,       PS2_R1,     PS2_L2,    PS2_R2};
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

uint8_t axis(float value) {
    // Preserve exact neutral 128 and endpoints 0/255.
    if (std::abs(value) <= deadzone)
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
    return pad;
}

DualShock2State keyboardPad(GLFWwindow* window, bool enterReserved) {
    DualShock2State pad;
    pad.reset();
    auto down = [window, enterReserved](int key) {
        return !(enterReserved && key == GLFW_KEY_ENTER) && glfwGetKey(window, key) == GLFW_PRESS;
    };
    for (unsigned bit = 0; bit < 16; ++bit)
        if (down(keys[bit]))
            pad.buttons &= ~(1u << bit);
    pad.right_x = down(GLFW_KEY_LEFT) ? 0 : down(GLFW_KEY_RIGHT) ? 255 : 128;
    pad.right_y = down(GLFW_KEY_UP) ? 0 : down(GLFW_KEY_DOWN) ? 255 : 128;
    digitalPressure(pad, 12);
    return pad;
}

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
    auto* window = static_cast<GLFWwindow*>(glfwWindow);
    const bool active = window && glfwGetWindowAttrib(window, GLFW_FOCUSED);
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads)
        pad.reset();
    std::array<int, 2> ports{};
    unsigned count = 0;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
        GLFWgamepadstate state;
        if (!glfwJoystickIsGamepad(jid) || !glfwGetGamepadState(jid, &state))
            continue;
        if (count < pads.size()) {
            ports[count] = jid;
            if (active)
                pads[count] = gamepad(state);
        }
        ++count;
    }
    {
        // Log gamepad visibility and focus changes so "connected but ignored" is diagnosable.
        static unsigned lastCount = ~0u;
        static int lastActive = -1;
        if (count != lastCount || int(active) != lastActive) {
            std::string names;
            for (unsigned i = 0; i < std::min<unsigned>(count, ports.size()); ++i) {
                const char* name = glfwGetGamepadName(ports[i]);
                names += std::string(i ? ", " : "") + (name ? name : "?");
            }
            std::fprintf(stderr, "[INPUT-LINUX] gamepads=%u focused=%d ports=[%s]\n", count,
                         int(active), names.c_str());
            lastCount = count;
            lastActive = int(active);
        }
    }
    DualShock2State keyPad;
    keyPad.reset();
    if (active)
        keyPad = keyboardPad(window, fullscreenChord(window));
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
    if ((port & 1) == 0 && includeKeyboard) {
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
