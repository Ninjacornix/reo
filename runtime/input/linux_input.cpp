// Linux keyboard input through raylib (GLFW) and gamepads through SDL2's game
// controller database (GLFW has no mapping for many pads, e.g. newer Xbox Elite 2
// firmware, and no rumble), for the native Linux build. SDL slots are opened in the
// same order as the launcher's (launcher/desktop/Platform/controllers_sdl.cpp), so
// "xbox:N" in the launcher is slot N here. Structure mirrors macos_input.mm.
#include "linux_input.h"
#include "raylib.h"
#include <SDL2/SDL.h>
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
    bool swapSticks = false, invertRightY = false, rumble = true;
    float deadzone = .15f;
    int device = -1; // -1 auto, -2 keyboard only, otherwise SDL controller slot.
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
        if (const char* value = std::getenv("REO_LINUX_RUMBLE")) rumble = *value != '0';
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

float stick(SDL_GameController* pad, SDL_GameControllerAxis which) {
    return std::clamp(SDL_GameControllerGetAxis(pad, which) / 32767.0f, -1.0f, 1.0f);
}

float trigger(SDL_GameController* pad, SDL_GameControllerAxis which) {
    return std::clamp(SDL_GameControllerGetAxis(pad, which) / 32767.0f, 0.0f, 1.0f);
}

// Mouse look for native camera mods (0132): requested from the game thread, captured on
// the window thread. Same rules as Windows (Win32ModalRender.cpp): windowed, capture starts
// after a click in the window (that click is not passed on); fullscreen captures on focus;
// C frees the cursor; losing focus releases it.
std::atomic<bool> mouseLookWanted{false}, mouseCaptured{false};
std::atomic<int> mouseDx{0}, mouseDy{0}, mouseWheel{0};
std::atomic<unsigned> mouseButtons{0};

// Window thread only (capture()).
bool mouseClickedIn = false, mouseFree = false, swallowClick = false, discardDelta = false;
std::array<SDL_GameController*, 4> slots{};
uint32_t appliedMotors = 0, appliedAt = 0;

bool openControllers() {
    static const bool ready = [] {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) return true;
        std::fprintf(stderr, "[INPUT-LINUX] SDL game controllers unavailable: %s\n", SDL_GetError());
        return false;
    }();
    if (!ready) return false;
    SDL_GameControllerUpdate();
    for (auto& pad : slots)
        if (pad && !SDL_GameControllerGetAttached(pad)) { SDL_GameControllerClose(pad); pad = nullptr; }
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (!SDL_IsGameController(i)) continue;
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        bool open = false;
        for (auto* pad : slots)
            if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == id) open = true;
        if (open) continue;
        for (auto& pad : slots)
            if (!pad) {
                if ((pad = SDL_GameControllerOpen(i)))
                    std::fprintf(stderr, "[INPUT-LINUX] controller connected: %s\n", SDL_GameControllerName(pad));
                break;
            }
    }
    return true;
}
}

void capture() {
    const bool active = IsWindowFocused();
    const bool sdl = openControllers();
    {
        static int lastCount = -1, lastActive = -1;
        int count = 0;
        for (auto* pad : slots) count += pad ? 1 : 0;
        if (count != lastCount || int(active) != lastActive) {
            std::fprintf(stderr, "[INPUT-LINUX] controllers=%d active=%d device=%d\n", count, int(active), config().device);
            lastCount = count;
            lastActive = int(active);
        }
    }
    std::array<DualShock2State, 2> pads;
    for (auto& pad : pads) pad.reset();
    if (sdl && active && config().device != -2) {
        unsigned port = 0;
        for (int slot = 0; slot < int(slots.size()) && port < pads.size(); ++slot) {
            SDL_GameController* source = slots[slot];
            if (!source) continue;
            if (config().device >= 0 && slot != config().device) continue;
            auto& pad = pads[port++];
            auto down = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(source, b) != 0; };
            button(pad, PS2_UP, down(SDL_CONTROLLER_BUTTON_DPAD_UP), 2);
            button(pad, PS2_DOWN, down(SDL_CONTROLLER_BUTTON_DPAD_DOWN), 3);
            button(pad, PS2_LEFT, down(SDL_CONTROLLER_BUTTON_DPAD_LEFT), 1);
            button(pad, PS2_RIGHT, down(SDL_CONTROLLER_BUTTON_DPAD_RIGHT), 0);
            button(pad, PS2_CROSS, down(SDL_CONTROLLER_BUTTON_A), 6);
            button(pad, PS2_CIRCLE, down(SDL_CONTROLLER_BUTTON_B), 5);
            button(pad, PS2_SQUARE, down(SDL_CONTROLLER_BUTTON_X), 7);
            button(pad, PS2_TRIANGLE, down(SDL_CONTROLLER_BUTTON_Y), 4);
            button(pad, PS2_L1, down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), 8);
            button(pad, PS2_R1, down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), 9);
            const float l2 = trigger(source, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
            const float r2 = trigger(source, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
            button(pad, PS2_L2, l2 > 0.12f, 10, l2);
            button(pad, PS2_R2, r2 > 0.12f, 11, r2);
            button(pad, PS2_START, down(SDL_CONTROLLER_BUTTON_START));
            button(pad, PS2_SELECT, down(SDL_CONTROLLER_BUTTON_BACK));
            button(pad, PS2_L3, down(SDL_CONTROLLER_BUTTON_LEFTSTICK));
            button(pad, PS2_R3, down(SDL_CONTROLLER_BUTTON_RIGHTSTICK));
            pad.left_x = axis(stick(source, SDL_CONTROLLER_AXIS_LEFTX));
            pad.left_y = axis(stick(source, SDL_CONTROLLER_AXIS_LEFTY));
            pad.right_x = axis(stick(source, SDL_CONTROLLER_AXIS_RIGHTX));
            pad.right_y = axis(stick(source, SDL_CONTROLLER_AXIS_RIGHTY));
        }
        // Rumble: low word drives the large (left) motor, high word the small one, as XInput.
        const uint32_t wanted = config().rumble ? motors.load(std::memory_order_relaxed) : 0;
        // SDL ends a rumble after its duration, so a steady one is renewed twice a second.
        const uint32_t now = SDL_GetTicks();
        if (wanted != appliedMotors || (wanted && now - appliedAt >= 500)) {
            for (int slot = 0; slot < int(slots.size()); ++slot)
                if (slots[slot] && (config().device < 0 || slot == config().device))
                    SDL_GameControllerRumble(slots[slot], uint16_t(wanted), uint16_t(wanted >> 16), wanted ? 1000 : 0);
            appliedMotors = wanted;
            appliedAt = now;
        }
    }
    {
        const bool wanted = mouseLookWanted.load(std::memory_order_relaxed);
        const bool captured = mouseCaptured.load(std::memory_order_relaxed);
        if (!active) mouseClickedIn = false;
        if (wanted && active && !captured && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            mouseFree = false;
            mouseClickedIn = swallowClick = true;
        }
        if (wanted && active && IsKeyReleased(KEY_C)) {
            mouseFree = !mouseFree;
            if (mouseFree) mouseClickedIn = false;
        }
        const bool fullscreen = IsWindowFullscreen() || IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
        const bool capture = wanted && active && !mouseFree && (fullscreen || mouseClickedIn);
        if (capture != captured) {
            if (capture) {
                DisableCursor();
                mouseDx.store(0); mouseDy.store(0); mouseWheel.store(0);
                discardDelta = true;  // the first delta includes the jump to the window centre
            } else {
                EnableCursor();
                mouseButtons.store(0);
            }
            mouseCaptured.store(capture);
        }
        if (capture) {
            const Vector2 delta = GetMouseDelta();
            if (!discardDelta) {
                mouseDx.fetch_add(int(std::lround(delta.x)));
                mouseDy.fetch_add(int(std::lround(delta.y)));
            }
            discardDelta = false;
            mouseWheel.fetch_add(int(std::lround(GetMouseWheelMove() * 120.0f)));  // Windows wheel units
            if (swallowClick && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) swallowClick = false;
            mouseButtons.store((IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !swallowClick ? 1u : 0u) |
                               (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) ? 2u : 0u) |
                               (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) ? 4u : 0u));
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

// Applied to the controllers by capture() on the window thread.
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

// Mouse look API for the runtime (patch 0138 forwards ps2HostSetMouseLook and friends).
void reoLinuxSetMouseLook(bool enabled) { reo::linux_input::mouseLookWanted.store(enabled); }
bool reoLinuxTakeMouseDelta(int* dx, int* dy, int* wheel) {
    using namespace reo::linux_input;
    if (dx) *dx = mouseDx.exchange(0);
    if (dy) *dy = mouseDy.exchange(0);
    if (wheel) *wheel = mouseWheel.exchange(0);
    return mouseCaptured.load();
}
unsigned reoLinuxMouseButtons() { return reo::linux_input::mouseButtons.load(); }
