// Linux keyboard and gamepad input through raylib (GLFW), for the native Linux
// build. Structure and configuration mirror macos_input.mm.
#include "linux_input.h"
#include "raylib.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace reo::linux_input {
namespace {
std::mutex mutex;
std::array<DualShock2State, 2> controllers{};
DualShock2State keyboard{};
bool focused = false;
std::atomic<uint32_t> motors{0};

struct Configuration {
    // PS2 bit order: Select, L3, R3, Start, Up, Right, Down, Left, L2, R2, L1, R1,
    // Triangle, Circle, Cross, Square. Defaults match the launcher's keyboard defaults.
    std::array<int, 16> key{KEY_BACKSPACE, KEY_Z, KEY_X, KEY_ENTER, KEY_W, KEY_D, KEY_S, KEY_A,
                            KEY_THREE, KEY_FOUR, KEY_ONE, KEY_TWO, KEY_R, KEY_E, KEY_SPACE, KEY_Q};
    std::array<int, 16> mapping{0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    std::array<int, 4> camera{KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT};
    bool swapSticks = false, invertRightY = false;
    float deadzone = .15f;
    int device = -1; // -1 auto, -2 keyboard, otherwise controller index.
    Configuration() {
        auto parse = [](const char* name, auto& result, int maximum) {
            const char* value = std::getenv(name);
            if (!value) return;
            auto parsed = result;
            for (unsigned i = 0; i < parsed.size(); ++i) {
                char* end = nullptr;
                long number = std::strtol(value, &end, 10);
                if (end == value || number < 0 || number > maximum ||
                    (i + 1 < parsed.size() ? *end != ',' : *end != 0)) return;
                parsed[i] = int(number);
                value = end + (i + 1 < parsed.size());
            }
            result = parsed;
        };
        parse("REO_LINUX_KEYS", key, 512);
        parse("REO_LINUX_CAMERA_KEYS", camera, 512);
        parse("REO_LINUX_PAD_MAPPING", mapping, 16);
        if (const char* value = std::getenv("REO_LINUX_SWAP_STICKS")) swapSticks = *value == '1';
        if (const char* value = std::getenv("REO_LINUX_INVERT_RIGHT_Y")) invertRightY = *value == '1';
        if (const char* value = std::getenv("REO_LINUX_DEADZONE"))
            deadzone = std::clamp(std::atoi(value), 0, 30) / 100.0f;
        if (const char* value = std::getenv("REO_LINUX_INPUT_DEVICE")) {
            if (std::strcmp(value, "keyboard") == 0) device = -2;
            else if (std::strcmp(value, "auto") != 0) device = std::clamp(std::atoi(value), 0, 3);
        }
    }
};
const Configuration& config() { static const Configuration value; return value; }

constexpr int pressureBits[12] = {5,7,4,6,12,13,14,15,10,11,8,9};
DualShock2State remap(const DualShock2State& source) {
    auto target = source;
    target.buttons = 0xffff;
    for (int i = 0; i < 16; ++i)
        if (config().mapping[i] < 16 && !(source.buttons & (1u << config().mapping[i]))) target.buttons &= ~(1u << i);
    for (int i = 0; i < 12; ++i) {
        const int sourceBit = config().mapping[pressureBits[i]];
        target.pressure[i] = (target.buttons & (1u << pressureBits[i])) ? 0 : 255;
        for (int j = 0; j < 12; ++j)
            if (pressureBits[j] == sourceBit) target.pressure[i] = source.pressure[j];
    }
    if (config().swapSticks) { std::swap(target.left_x, target.right_x); std::swap(target.left_y, target.right_y); }
    if (config().invertRightY) target.right_y = target.right_y == 128 ? 128 : uint8_t(255 - target.right_y);
    return target;
}

void button(DualShock2State& pad, PS2Button bit, bool pressed, int pressure = -1, float value = 1.0f) {
    if (pressed) pad.buttons &= ~bit;
    if (pressure >= 0)
        pad.pressure[pressure] = static_cast<uint8_t>(std::lround(std::clamp(pressed ? value : 0.0f, 0.0f, 1.0f) * 255));
}

uint8_t axis(float value) {
    if (std::abs(value) <= config().deadzone) return 128;
    return static_cast<uint8_t>(std::clamp(std::lround(128.0f + value * (value < 0 ? 128.0f : 127.0f)), 0l, 255l));
}

// raylib reports triggers from -1 (released) to 1 (fully pressed).
float trigger(int gamepad, int axisIndex) {
    return std::clamp((GetGamepadAxisMovement(gamepad, axisIndex) + 1.0f) * 0.5f, 0.0f, 1.0f);
}
}

void capture() {
    const bool active = IsWindowFocused();
    {
        static int lastCount = -1, lastActive = -1;
        int count = 0;
        for (int i = 0; i < 4; ++i) count += IsGamepadAvailable(i) ? 1 : 0;
        if (count != lastCount || int(active) != lastActive) {
            std::fprintf(stderr, "[INPUT-LINUX] controllers=%d active=%d device=%d\n", count, int(active), config().device);
            lastCount = count;
            lastActive = int(active);
        }
    }
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads) pad.reset();
    if (active && config().device != -2) {
        unsigned port = 0;
        for (int gamepad = 0; gamepad < 4 && port < pads.size(); ++gamepad) {
            if (!IsGamepadAvailable(gamepad)) continue;
            if (config().device >= 0 && gamepad != config().device) continue;
            auto& pad = pads[port++];
            auto down = [&](int b) { return IsGamepadButtonDown(gamepad, b); };
            button(pad, PS2_UP, down(GAMEPAD_BUTTON_LEFT_FACE_UP), 2);
            button(pad, PS2_DOWN, down(GAMEPAD_BUTTON_LEFT_FACE_DOWN), 3);
            button(pad, PS2_LEFT, down(GAMEPAD_BUTTON_LEFT_FACE_LEFT), 1);
            button(pad, PS2_RIGHT, down(GAMEPAD_BUTTON_LEFT_FACE_RIGHT), 0);
            button(pad, PS2_CROSS, down(GAMEPAD_BUTTON_RIGHT_FACE_DOWN), 6);
            button(pad, PS2_CIRCLE, down(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT), 5);
            button(pad, PS2_SQUARE, down(GAMEPAD_BUTTON_RIGHT_FACE_LEFT), 7);
            button(pad, PS2_TRIANGLE, down(GAMEPAD_BUTTON_RIGHT_FACE_UP), 4);
            button(pad, PS2_L1, down(GAMEPAD_BUTTON_LEFT_TRIGGER_1), 8);
            button(pad, PS2_R1, down(GAMEPAD_BUTTON_RIGHT_TRIGGER_1), 9);
            const float l2 = trigger(gamepad, GAMEPAD_AXIS_LEFT_TRIGGER);
            const float r2 = trigger(gamepad, GAMEPAD_AXIS_RIGHT_TRIGGER);
            button(pad, PS2_L2, l2 > 0.12f || down(GAMEPAD_BUTTON_LEFT_TRIGGER_2), 10, std::max(l2, 0.12f));
            button(pad, PS2_R2, r2 > 0.12f || down(GAMEPAD_BUTTON_RIGHT_TRIGGER_2), 11, std::max(r2, 0.12f));
            button(pad, PS2_START, down(GAMEPAD_BUTTON_MIDDLE_RIGHT));
            button(pad, PS2_SELECT, down(GAMEPAD_BUTTON_MIDDLE_LEFT));
            button(pad, PS2_L3, down(GAMEPAD_BUTTON_LEFT_THUMB));
            button(pad, PS2_R3, down(GAMEPAD_BUTTON_RIGHT_THUMB));
            pad.left_x = axis(GetGamepadAxisMovement(gamepad, GAMEPAD_AXIS_LEFT_X));
            pad.left_y = axis(GetGamepadAxisMovement(gamepad, GAMEPAD_AXIS_LEFT_Y));
            pad.right_x = axis(GetGamepadAxisMovement(gamepad, GAMEPAD_AXIS_RIGHT_X));
            pad.right_y = axis(GetGamepadAxisMovement(gamepad, GAMEPAD_AXIS_RIGHT_Y));
        }
    }
    DualShock2State keyPad;
    keyPad.reset();
    if (active) {
        auto keyDown = [](int code) { return code > 0 && IsKeyDown(code); };
        for (unsigned bit = 0; bit < 16; ++bit)
            if (keyDown(config().key[bit])) keyPad.buttons &= ~(1u << bit);
        keyPad.right_x = keyDown(config().camera[2]) ? 0 : keyDown(config().camera[3]) ? 255 : 128;
        keyPad.right_y = keyDown(config().camera[0]) ? 0 : keyDown(config().camera[1]) ? 255 : 128;
    }
    static constexpr PS2Button pressureButtons[] = {PS2_RIGHT, PS2_LEFT, PS2_UP, PS2_DOWN,
        PS2_TRIANGLE, PS2_CIRCLE, PS2_CROSS, PS2_SQUARE, PS2_L1, PS2_R1, PS2_L2, PS2_R2};
    for (unsigned i = 0; i < 12; ++i)
        keyPad.pressure[i] = (keyPad.buttons & pressureButtons[i]) ? 0 : 255;
    std::lock_guard lock(mutex);
    for (auto& pad : pads) pad = remap(pad);
    controllers = pads;
    keyboard = keyPad;
    focused = active;
}

// raylib's GLFW backend has no rumble output; the value is kept for a later backend.
void rumble(uint32_t value) { motors.store(value, std::memory_order_relaxed); }

DualShock2State read(int port, bool includeKeyboard) {
    std::lock_guard lock(mutex);
    DualShock2State result;
    result.reset();
    if (!focused) return result;
    result = controllers[port & 1];
    if ((port & 1) == 0 && includeKeyboard && config().device < 0) {
        result.buttons &= keyboard.buttons;
        for (unsigned i = 0; i < 12; ++i)
            result.pressure[i] = std::max(result.pressure[i], keyboard.pressure[i]);
        if (keyboard.right_x != 128) result.right_x = keyboard.right_x;
        if (keyboard.right_y != 128) result.right_y = keyboard.right_y;
    }
    return result;
}
}
