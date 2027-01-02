#include "../../runtime/input/linux_input.h"
#include <GLFW/glfw3.h>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <linux/input.h>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace reo;

// Simulated GLFW: the calls linux_input.cpp makes.
namespace {
struct Joystick {
    std::string name, guid;
    GLFWgamepadstate state{};
    bool gamepad = true;
};
std::map<int, Joystick> joysticks;
std::set<int> keys, mouseButtons;
bool windowFocused = true, windowHovered = true;
int cursorMode = GLFW_CURSOR_NORMAL, rawMotion = GLFW_FALSE;
double cursorX = 0, cursorY = 0;
int otherEnters = 0;
GLFWcursorenterfun enterCallback = [](GLFWwindow*, int) { ++otherEnters; };
int otherScrolls = 0; // Scroll events that reached the callback installed before ours.
GLFWscrollfun scrollCallback = [](GLFWwindow*, double, double) { ++otherScrolls; };
int windowStorage = 0;
int fullscreenToggles = 0;

const Joystick* joystick(int jid) {
    const auto found = joysticks.find(jid);
    return found == joysticks.end() ? nullptr : &found->second;
}
} // namespace

void reoLinuxToggleFullscreen(void*) {
    ++fullscreenToggles;
}

int glfwGetKey(GLFWwindow*, int key) {
    return keys.count(key) ? GLFW_PRESS : GLFW_RELEASE;
}
int glfwGetMouseButton(GLFWwindow*, int button) {
    return mouseButtons.count(button) ? GLFW_PRESS : GLFW_RELEASE;
}
int glfwGetWindowAttrib(GLFWwindow*, int attribute) {
    return attribute == GLFW_FOCUSED ? windowFocused : attribute == GLFW_HOVERED && windowHovered;
}
void glfwGetCursorPos(GLFWwindow*, double* x, double* y) {
    *x = cursorX;
    *y = cursorY;
}
void glfwSetInputMode(GLFWwindow*, int mode, int value) {
    (mode == GLFW_CURSOR ? cursorMode : rawMotion) = value;
}
int glfwRawMouseMotionSupported() {
    return GLFW_TRUE;
}
GLFWcursorenterfun glfwSetCursorEnterCallback(GLFWwindow*, GLFWcursorenterfun callback) {
    std::swap(enterCallback, callback);
    return callback;
}
GLFWscrollfun glfwSetScrollCallback(GLFWwindow*, GLFWscrollfun callback) {
    std::swap(scrollCallback, callback);
    return callback;
}
int glfwJoystickIsGamepad(int jid) {
    const auto* found = joystick(jid);
    return found && found->gamepad;
}
int glfwGetGamepadState(int jid, GLFWgamepadstate* state) {
    const auto* found = joystick(jid);
    if (!found || !found->gamepad)
        return GLFW_FALSE;
    *state = found->state;
    return GLFW_TRUE;
}
const char* glfwGetGamepadName(int jid) {
    return glfwGetJoystickName(jid);
}
const char* glfwGetJoystickName(int jid) {
    const auto* found = joystick(jid);
    return found ? found->name.c_str() : nullptr;
}
const char* glfwGetJoystickGUID(int jid) {
    const auto* found = joystick(jid);
    return found ? found->guid.c_str() : nullptr;
}

// Simulated evdev: /dev/input and /sys/class/input resolve inside a temporary directory, and
// force feedback requests on the nodes opened there are recorded instead of reaching the kernel.
namespace {
std::string root;
std::map<int, std::string> nodes; // Descriptor to node name, for the last open of each one.
std::vector<std::string> opened;
std::vector<ff_effect> uploads;
std::vector<input_event> events;
bool rumbleSupported = true, writesFail = false;

std::string redirect(const char* path) {
    for (const char* prefix : {"/dev/input", "/sys/class/input"})
        if (!root.empty() && std::strncmp(path, prefix, std::strlen(prefix)) == 0)
            return root + path;
    return path;
}
template <typename Function> Function* real(const char* name) {
    return reinterpret_cast<Function*>(dlsym(RTLD_NEXT, name));
}
} // namespace

extern "C" int open(const char* path, int flags, ...) {
    va_list arguments;
    va_start(arguments, flags);
    const mode_t mode = flags & O_CREAT ? mode_t(va_arg(arguments, int)) : 0;
    va_end(arguments);
    const std::string target = redirect(path);
    const int fd = real<int(const char*, int, ...)>("open")(target.c_str(), flags, mode);
    if (fd >= 0 && target != path) {
        nodes[fd] = path;
        opened.push_back(path);
    }
    return fd;
}
extern "C" DIR* opendir(const char* path) {
    return real<DIR*(const char*)>("opendir")(redirect(path).c_str());
}
extern "C" FILE* fopen(const char* path, const char* mode) {
    return real<FILE*(const char*, const char*)>("fopen")(redirect(path).c_str(), mode);
}
extern "C" FILE* fopen64(const char* path, const char* mode) {
    return real<FILE*(const char*, const char*)>("fopen64")(redirect(path).c_str(), mode);
}
extern "C" int ioctl(int fd, unsigned long request, ...) noexcept {
    va_list arguments;
    va_start(arguments, request);
    void* data = va_arg(arguments, void*);
    va_end(arguments);
    if (!nodes.count(fd))
        return real<int(int, unsigned long, ...)>("ioctl")(fd, request, data);
    if (request == EVIOCSFF) {
        auto* effect = static_cast<ff_effect*>(data);
        if (effect->id < 0)
            effect->id = 7;
        uploads.push_back(*effect);
        return 0;
    }
    if (_IOC_TYPE(request) == 'E' && _IOC_NR(request) == 0x20 + EV_FF) {
        std::memset(data, 0, _IOC_SIZE(request));
        if (rumbleSupported)
            static_cast<uint8_t*>(data)[FF_RUMBLE / 8] |= 1 << FF_RUMBLE % 8;
        return int(_IOC_SIZE(request));
    }
    errno = EINVAL;
    return -1;
}
extern "C" ssize_t write(int fd, const void* data, size_t size) {
    if (!nodes.count(fd))
        return real<ssize_t(int, const void*, size_t)>("write")(fd, data, size);
    if (writesFail || size != sizeof(input_event)) {
        errno = writesFail ? ENODEV : EINVAL;
        return -1;
    }
    events.push_back(*static_cast<const input_event*>(data));
    return ssize_t(size);
}

namespace {
#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition))                                                                          \
            throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #condition);        \
    } while (false)

constexpr char dualShock3[] = "Sony PLAYSTATION(R)3 Controller";
constexpr char dualShock3Guid[] = "030000004c0500006802000011810000";

DualShock2State sample(int port = 0, bool keyboard = true) {
    linux_input::capture(&windowStorage);
    return linux_input::read(port, keyboard);
}
bool neutral(const DualShock2State& pad) {
    DualShock2State rest;
    rest.reset();
    return std::memcmp(&pad, &rest, sizeof(pad)) == 0;
}
Joystick& connect(int jid, const char* name = dualShock3, const char* guid = dualShock3Guid) {
    auto& pad = joysticks[jid];
    pad.name = name;
    pad.guid = guid;
    pad.state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1;
    pad.state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1;
    return pad;
}
void addNode(const std::string& event, const std::string& name, const char* bus, const char* vendor,
             const char* product, const char* version) {
    const std::string device = root + "/sys/class/input/" + event + "/device";
    std::filesystem::create_directories(device + "/id");
    std::filesystem::create_directories(root + "/dev/input");
    std::ofstream(root + "/dev/input/" + event) << "";
    std::ofstream(device + "/name") << name << '\n';
    std::ofstream(device + "/id/bustype") << bus << '\n';
    std::ofstream(device + "/id/vendor") << vendor << '\n';
    std::ofstream(device + "/id/product") << product << '\n';
    std::ofstream(device + "/id/version") << version << '\n';
}
void addDualShock3(const std::string& event) {
    addNode(event, dualShock3, "0003", "054c", "0268", "8111");
}

struct Press {
    int input;
    uint16_t bit;
    int pressure; // Index in DualShock2State::pressure, or -1.
};
constexpr Press defaultKeys[] = {
    {GLFW_KEY_BACKSPACE, PS2_SELECT, -1},
    {GLFW_KEY_Z, PS2_L3, -1},
    {GLFW_KEY_X, PS2_R3, -1},
    {GLFW_KEY_ENTER, PS2_START, -1},
    {GLFW_KEY_W, PS2_UP, 2},
    {GLFW_KEY_D, PS2_RIGHT, 0},
    {GLFW_KEY_S, PS2_DOWN, 3},
    {GLFW_KEY_A, PS2_LEFT, 1},
    {GLFW_KEY_3, PS2_L2, 10},
    {GLFW_KEY_4, PS2_R2, 11},
    {GLFW_KEY_1, PS2_L1, 8},
    {GLFW_KEY_2, PS2_R1, 9},
    {GLFW_KEY_R, PS2_TRIANGLE, 4},
    {GLFW_KEY_E, PS2_CIRCLE, 5},
    {GLFW_KEY_SPACE, PS2_CROSS, 6},
    {GLFW_KEY_Q, PS2_SQUARE, 7},
};
constexpr Press padButtons[] = {
    {GLFW_GAMEPAD_BUTTON_BACK, PS2_SELECT, -1},    {GLFW_GAMEPAD_BUTTON_LEFT_THUMB, PS2_L3, -1},
    {GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, PS2_R3, -1}, {GLFW_GAMEPAD_BUTTON_START, PS2_START, -1},
    {GLFW_GAMEPAD_BUTTON_DPAD_UP, PS2_UP, 2},      {GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, PS2_RIGHT, 0},
    {GLFW_GAMEPAD_BUTTON_DPAD_DOWN, PS2_DOWN, 3},  {GLFW_GAMEPAD_BUTTON_DPAD_LEFT, PS2_LEFT, 1},
    {GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, PS2_L1, 8},  {GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, PS2_R1, 9},
    {GLFW_GAMEPAD_BUTTON_Y, PS2_TRIANGLE, 4},      {GLFW_GAMEPAD_BUTTON_B, PS2_CIRCLE, 5},
    {GLFW_GAMEPAD_BUTTON_A, PS2_CROSS, 6},         {GLFW_GAMEPAD_BUTTON_X, PS2_SQUARE, 7},
};

// Only this button is down, fully pressed, with both sticks centred.
bool only(const DualShock2State& pad, const Press& press) {
    DualShock2State expected;
    expected.reset();
    expected.buttons = uint16_t(~press.bit);
    if (press.pressure >= 0)
        expected.pressure[press.pressure] = 255;
    return std::memcmp(&pad, &expected, sizeof(pad)) == 0;
}
void checkDefaultKeys() {
    for (const auto& press : defaultKeys) {
        keys = {press.input};
        CHECK(only(sample(), press));
    }
    keys.clear();
}

void fullscreenShortcut() {
    keys = {GLFW_KEY_LEFT_CONTROL, GLFW_KEY_ENTER};
    CHECK(neutral(sample()));
    CHECK(neutral(sample()));
    keys.erase(GLFW_KEY_LEFT_CONTROL);
    CHECK(neutral(sample()));
    CHECK(fullscreenToggles == 1);
    keys.clear();
    CHECK(neutral(sample()));
    keys = {GLFW_KEY_ENTER};
    CHECK(only(sample(), {GLFW_KEY_ENTER, PS2_START, -1}));
    CHECK(fullscreenToggles == 1);
}

void keyboardDefaults() {
    CHECK(neutral(sample()));
    checkDefaultKeys();
    keys = {GLFW_KEY_UP, GLFW_KEY_LEFT};
    CHECK(sample().right_y == 0 && sample().right_x == 0);
    keys = {GLFW_KEY_DOWN, GLFW_KEY_RIGHT};
    CHECK(sample().right_y == 255 && sample().right_x == 255);
    keys = {GLFW_KEY_SPACE};
    CHECK(neutral(sample(1)));
    CHECK(neutral(sample(0, false)));
    windowFocused = false;
    CHECK(neutral(sample()));
}

void gamepadButtons() {
    connect(GLFW_JOYSTICK_1, "Flight stick").gamepad = false;
    auto& first = connect(GLFW_JOYSTICK_3);
    auto& second = connect(GLFW_JOYSTICK_5);
    CHECK(neutral(sample(0)) && neutral(sample(1)));
    for (const auto& press : padButtons) {
        first.state.buttons[press.input] = GLFW_PRESS;
        CHECK(only(sample(0), press) && neutral(sample(1)));
        first.state.buttons[press.input] = GLFW_RELEASE;
        second.state.buttons[press.input] = GLFW_PRESS;
        CHECK(only(sample(1), press) && neutral(sample(0)));
        second.state.buttons[press.input] = GLFW_RELEASE;
    }
    // The keyboard adds to the first gamepad.
    first.state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    keys = {GLFW_KEY_W};
    CHECK(sample().buttons == uint16_t(~(PS2_CROSS | PS2_UP)));
    windowFocused = false;
    CHECK(neutral(sample()));
}

void gamepadAxes() {
    auto& axes = connect(GLFW_JOYSTICK_1).state.axes;
    axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -.9f; // 5% pulled.
    CHECK(sample().buttons == 0xffff && sample().pressure[10] == 13);
    axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = 0;
    CHECK(sample().buttons == uint16_t(~PS2_L2) && sample().pressure[10] == 128);
    axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = -1;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = 1;
    CHECK(sample().buttons == uint16_t(~PS2_R2) && sample().pressure[11] == 255);
    axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = -1;
    axes[GLFW_GAMEPAD_AXIS_LEFT_X] = -1;
    axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 1;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = .5f;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = -.5f;
    auto pad = sample();
    CHECK(pad.left_x == 0 && pad.left_y == 255 && pad.right_x == 192 && pad.right_y == 64);
    axes[GLFW_GAMEPAD_AXIS_LEFT_X] = .14f;
    axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = .16f;
    CHECK(sample().left_x == 128 && sample().left_y == 148);
}

void keyOverrides() {
    // Select on F1, L3 unbound, the rest unchanged.
    keys = {GLFW_KEY_F1};
    CHECK(sample().buttons == uint16_t(~PS2_SELECT));
    keys = {GLFW_KEY_BACKSPACE, GLFW_KEY_Z};
    CHECK(sample().buttons == 0xffff);
    keys = {GLFW_KEY_SPACE};
    CHECK(sample().buttons == uint16_t(~PS2_CROSS));
    keys = {GLFW_KEY_I, GLFW_KEY_J};
    CHECK(sample().right_y == 0 && sample().right_x == 0);
    keys = {GLFW_KEY_K, GLFW_KEY_L};
    CHECK(sample().right_y == 255 && sample().right_x == 255);
    keys = {GLFW_KEY_UP, GLFW_KEY_LEFT};
    CHECK(neutral(sample()));
}

void malformedKeys() {
    checkDefaultKeys();
}

void padMapping() {
    // Cross and Circle swapped, Square pressed by L2, Triangle unmapped.
    auto& state = connect(GLFW_JOYSTICK_1).state;
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    CHECK(only(sample(), {0, PS2_CIRCLE, 5}));
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_RELEASE;
    state.buttons[GLFW_GAMEPAD_BUTTON_B] = GLFW_PRESS;
    CHECK(only(sample(), {0, PS2_CROSS, 6}));
    state.buttons[GLFW_GAMEPAD_BUTTON_B] = GLFW_RELEASE;
    state.buttons[GLFW_GAMEPAD_BUTTON_Y] = GLFW_PRESS;
    CHECK(neutral(sample()));
    state.buttons[GLFW_GAMEPAD_BUTTON_Y] = GLFW_RELEASE;
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = 0;
    CHECK(sample().buttons == uint16_t(~(PS2_L2 | PS2_SQUARE)));
    CHECK(sample().pressure[7] == 128 && sample().pressure[10] == 128);
}

void stickOverrides() {
    auto& axes = connect(GLFW_JOYSTICK_1).state.axes;
    CHECK(neutral(sample()));
    axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 1;
    axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 1;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = -1;
    axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = .29f; // Inside the 30% dead zone.
    const auto pad = sample();
    CHECK(pad.right_x == 255 && pad.right_y == 0 && pad.left_x == 0 && pad.left_y == 128);
}

void keyboardDevice() {
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1).state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    linux_input::rumble(0xffff);
    CHECK(neutral(sample()));
    keys = {GLFW_KEY_SPACE};
    CHECK(only(sample(), {0, PS2_CROSS, 6}));
    CHECK(opened.empty());
}

void secondGamepad() {
    connect(GLFW_JOYSTICK_1).state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    connect(GLFW_JOYSTICK_2).state.buttons[GLFW_GAMEPAD_BUTTON_B] = GLFW_PRESS;
    keys = {GLFW_KEY_W};
    CHECK(only(sample(0), {0, PS2_CIRCLE, 5}));
    CHECK(neutral(sample(1)));
}

void rumblePlays() {
    addNode("event2", "Sony PLAYSTATION(R)3 Controller Motion Sensors", "0003", "054c", "0268",
            "8111");
    addNode("event3", dualShock3, "0003", "054c", "05c4", "8111");
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1);
    sample();
    CHECK(opened == std::vector<std::string>{"/dev/input/event4"});
    CHECK(uploads.empty() && events.empty());

    linux_input::rumble(0x1234u | 0xffffu << 16);
    sample();
    CHECK(uploads.size() == 1 && events.size() == 1);
    CHECK(uploads[0].type == FF_RUMBLE && uploads[0].replay.length == 200);
    CHECK(uploads[0].u.rumble.strong_magnitude == 0x1234);
    CHECK(uploads[0].u.rumble.weak_magnitude == 0xffff);
    CHECK(events[0].type == EV_FF && events[0].code == 7 && events[0].value == 1);

    // The 200 ms effect is played again before it ends, without another upload.
    std::this_thread::sleep_for(std::chrono::milliseconds(110));
    sample();
    CHECK(uploads.size() == 1 && events.size() == 2 && events[1].value == 1);

    // A new speed reuses the effect.
    linux_input::rumble(0x4000);
    sample();
    CHECK(uploads.size() == 2 && uploads[1].id == 7 && events.size() == 3);

    // Losing focus stops the motors.
    windowFocused = false;
    sample();
    CHECK(events.size() == 4 && events[3].value == 0);
    sample();
    CHECK(events.size() == 4);

    // Unplugging closes the node.
    const int fd = nodes.begin()->first;
    CHECK(fcntl(fd, F_GETFD) >= 0);
    joysticks.clear();
    sample();
    CHECK(fcntl(fd, F_GETFD) < 0);
}

struct Motion {
    int x = -1, y = -1, wheel = -1;
    bool captured = false;
    bool is(int dx, int dy, int notches) const {
        return x == dx && y == dy && wheel == notches;
    }
};
Motion motion() {
    sample();
    Motion result;
    result.captured = ps2HostTakeMouseDelta(&result.x, &result.y, &result.wheel);
    return result;
}

void mouseLook() {
    // Nothing is captured before the camera asks for it.
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(!motion().captured && cursorMode == GLFW_CURSOR_NORMAL);
    mouseButtons.clear();
    ps2HostSetMouseLook(true);
    CHECK(!motion().captured);

    // A click outside the window does nothing; one inside captures and stays out of the game.
    windowHovered = false;
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(!motion().captured);
    mouseButtons.clear();
    motion();
    windowHovered = true;
    cursorX = 100;
    cursorY = 50;
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    auto moved = motion();
    CHECK(moved.captured && moved.is(0, 0, 0) && ps2HostMouseButtons() == 0);
    CHECK(cursorMode == GLFW_CURSOR_DISABLED && rawMotion == GLFW_TRUE);
    mouseButtons.clear();
    motion();
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT};
    motion();
    CHECK(ps2HostMouseButtons() == 3);
    mouseButtons.clear();

    // Motion is relative and taken once, slow motion adds up, and a wheel notch is 120.
    cursorX += 12;
    cursorY -= 5;
    scrollCallback(nullptr, 0, -1);
    CHECK(motion().is(12, -5, -120) && otherScrolls == 1);
    CHECK(motion().is(0, 0, 0) && ps2HostMouseButtons() == 0);
    cursorX += .6;
    CHECK(motion().is(0, 0, 0));
    cursorX += .6;
    CHECK(motion().is(1, 0, 0));

    // Motion made while the camera does not run is dropped.
    cursorX += 500;
    sample();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(motion().is(0, 0, 0));
    cursorX += 3;
    CHECK(motion().is(3, 0, 0));

    // A pointer entering the window replaces the accumulated position: that is not motion.
    cursorX += 7;
    enterCallback(nullptr, GLFW_TRUE);
    cursorX = 960;
    cursorY = 540;
    CHECK(motion().is(7, 0, 0) && otherEnters == 1);
    cursorX += 3;
    CHECK(motion().is(3, 0, 0));

    // C frees the cursor, and holding it does not matter.
    keys = {GLFW_KEY_C};
    CHECK(!motion().captured && cursorMode == GLFW_CURSOR_NORMAL);
    CHECK(!motion().captured);
    keys.clear();
    CHECK(!motion().captured);

    // A second press captures it again, without a jump, and holding it does not matter either.
    cursorX += 300;
    keys = {GLFW_KEY_C};
    moved = motion();
    CHECK(moved.captured && moved.is(0, 0, 0) && cursorMode == GLFW_CURSOR_DISABLED);
    CHECK(motion().captured);
    keys.clear();
    cursorX += 3;
    CHECK(motion().is(3, 0, 0));
    keys = {GLFW_KEY_C};
    CHECK(!motion().captured && cursorMode == GLFW_CURSOR_NORMAL);
    keys.clear();
}

// REO_LINUX_MOUSE_BUTTONS also works with mouse look, except for the click that captures.
void mouseLookButtonsMapped() {
    ps2HostSetMouseLook(true);
    CHECK(neutral(sample()));
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(neutral(sample()) && cursorMode == GLFW_CURSOR_DISABLED);
    CHECK(neutral(sample()));
    mouseButtons.clear();
    CHECK(neutral(sample()));
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT};
    CHECK(sample().buttons == uint16_t(~(PS2_CROSS | PS2_R1)));
}

void mouseLookFocusLoss() {
    ps2HostSetMouseLook(true);
    motion();
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(motion().captured);
    // GLFW only releases its pointer grab on FocusOut while the mode is still disabled.
    windowFocused = false;
    CHECK(!motion().captured && cursorMode == GLFW_CURSOR_DISABLED && ps2HostMouseButtons() == 0);
    // Returning leaves the cursor free until the next click.
    mouseButtons.clear();
    windowFocused = true;
    CHECK(!motion().captured && cursorMode == GLFW_CURSOR_NORMAL);
    CHECK(!motion().captured);
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(motion().captured && cursorMode == GLFW_CURSOR_DISABLED);
}

void cameraMovement() {
    // The movement keys drive the left stick and leave the D-pad alone.
    const auto stick = [](std::set<int> held, int x, int y) {
        keys = std::move(held);
        const auto pad = sample();
        return pad.left_x == x && pad.left_y == y && pad.buttons == 0xffff;
    };
    CHECK(stick({GLFW_KEY_W}, 128, 0) && stick({GLFW_KEY_S}, 128, 255));
    CHECK(stick({GLFW_KEY_A}, 0, 128) && stick({GLFW_KEY_D}, 255, 128));
    CHECK(stick({GLFW_KEY_W, GLFW_KEY_D}, 255, 0));
    CHECK(stick({GLFW_KEY_W, GLFW_KEY_S}, 128, 128));
    keys = {GLFW_KEY_SPACE, GLFW_KEY_UP};
    CHECK(sample().buttons == uint16_t(~PS2_CROSS) && sample().right_y == 0);
    // A gamepad stick still works when no movement key is held.
    keys.clear();
    connect(GLFW_JOYSTICK_1).state.axes[GLFW_GAMEPAD_AXIS_LEFT_X] = 1;
    CHECK(sample().left_x == 255);
}

void rumbleIdenticalPads() {
    addDualShock3("event4");
    addDualShock3("event5");
    // The second pad belongs to the second matching node of the directory.
    std::vector<std::string> order;
    DIR* directory = opendir("/dev/input");
    CHECK(directory);
    while (const dirent* entry = readdir(directory))
        if (entry->d_name[0] != '.')
            order.push_back(std::string("/dev/input/") + entry->d_name);
    closedir(directory);
    CHECK(order.size() == 2);
    connect(GLFW_JOYSTICK_1);
    connect(GLFW_JOYSTICK_2);
    sample();
    CHECK(opened == std::vector<std::string>{order[1]});
}

void rumbleWithoutIds() {
    // GLFW builds the GUID from the name when the device has no ids.
    addNode("event6", "Virtual Pad", "0005", "0000", "0000", "0000");
    connect(GLFW_JOYSTICK_1, "Virtual Pad", "050000005669727475616c2050616400");
    sample();
    CHECK(opened == std::vector<std::string>{"/dev/input/event6"});
}

void rumbleUnsupported() {
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1);
    rumbleSupported = false;
    linux_input::rumble(0xffff);
    sample();
    sample();
    CHECK(opened.size() == 1 && uploads.empty() && events.empty());
    CHECK(fcntl(nodes.begin()->first, F_GETFD) < 0);
}

void rumbleWriteError() {
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1).state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    writesFail = true;
    linux_input::rumble(0xffff);
    CHECK(only(sample(), {0, PS2_CROSS, 6}));
    CHECK(uploads.size() == 1 && fcntl(nodes.begin()->first, F_GETFD) < 0);
    sample();
    CHECK(uploads.size() == 1);
}

void rumbleDisabled() {
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1);
    linux_input::rumble(0xffff);
    sample();
    CHECK(opened.empty());
}

// REO_LINUX_MOUSE_BUTTONS=14,11,16: left is Cross, right is R1, middle is unmapped.
void mouseButtonsMapped() {
    CHECK(neutral(sample()));
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    CHECK(sample().buttons == uint16_t(~PS2_CROSS) && sample().pressure[6] == 255);
    mouseButtons = {GLFW_MOUSE_BUTTON_RIGHT};
    CHECK(sample().buttons == uint16_t(~PS2_R1) && sample().pressure[9] == 255);
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT};
    keys = {GLFW_KEY_W};
    CHECK(sample().buttons == uint16_t(~(PS2_CROSS | PS2_R1 | PS2_UP)));
    CHECK(neutral(sample(1)) && neutral(sample(0, false)));
    keys.clear();
    mouseButtons = {GLFW_MOUSE_BUTTON_MIDDLE};
    CHECK(neutral(sample()));
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT};
    windowFocused = false;
    CHECK(neutral(sample()));
}
void mouseButtonsIgnored() {
    mouseButtons = {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT, GLFW_MOUSE_BUTTON_MIDDLE};
    CHECK(neutral(sample()));
}

// Replaces the live settings file as the launcher does, and waits for the next reload.
void publish(const std::string& controls) {
    const std::string path = std::getenv("REO_MACOS_LIVE_SETTINGS");
    std::ofstream(path + ".new") << "100,100,100,100,100\n1\n" << controls;
    std::filesystem::rename(path + ".new", path);
    std::this_thread::sleep_for(std::chrono::milliseconds(260));
}

void liveControls() {
    // No file yet: the launch values stay.
    auto& state = connect(GLFW_JOYSTICK_1).state;
    keys = {GLFW_KEY_SPACE};
    CHECK(only(sample(), {0, PS2_CROSS, 6}));

    // Rebinding a held key releases the old button.
    publish("REO_LINUX_KEYS=259,90,88,257,87,68,83,65,51,52,49,50,82,32,74,81\n"
            "REO_LINUX_CAMERA_KEYS=73,75,74,76\n");
    CHECK(only(sample(), {0, PS2_CIRCLE, 5}));
    keys = {GLFW_KEY_I};
    CHECK(sample().right_y == 0);
    keys.clear();

    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_PRESS;
    CHECK(only(sample(), {0, PS2_CROSS, 6}));
    publish("REO_LINUX_PAD_MAPPING=0,1,2,3,4,5,6,7,8,9,10,11,12,14,13,15\n");
    CHECK(only(sample(), {0, PS2_CIRCLE, 5}));
    // The device change releases the held gamepad button; auto brings it back.
    publish("REO_LINUX_INPUT_DEVICE=keyboard\n");
    CHECK(neutral(sample()));
    publish("REO_LINUX_INPUT_DEVICE=auto\n");
    CHECK(only(sample(), {0, PS2_CIRCLE, 5}));
    // A selected gamepad disables the keyboard.
    state.buttons[GLFW_GAMEPAD_BUTTON_A] = GLFW_RELEASE;
    keys = {GLFW_KEY_W};
    CHECK(sample().buttons == uint16_t(~PS2_UP));
    publish("REO_LINUX_INPUT_DEVICE=0\n");
    CHECK(neutral(sample()));

    state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = .2f;
    CHECK(sample().left_y != 128);
    publish("REO_LINUX_DEADZONE=30\n");
    CHECK(neutral(sample()));
    state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = 1;
    publish("REO_LINUX_SWAP_STICKS=1\nREO_LINUX_INVERT_RIGHT_Y=1\n");
    CHECK(sample().left_y == 128 && sample().right_y == 0);
    // Malformed and missing values keep the current ones.
    publish("REO_LINUX_PAD_MAPPING=0,1\nREO_LINUX_KEYS=\n");
    CHECK(sample().right_y == 0);
}

void liveRumble() {
    addDualShock3("event4");
    connect(GLFW_JOYSTICK_1);
    linux_input::rumble(0xffff);
    sample();
    CHECK(events.size() == 1 && events[0].value == 1);
    const int fd = nodes.begin()->first;
    // Closing the node stops the effect.
    publish("REO_LINUX_RUMBLE=0\n");
    sample();
    CHECK(fcntl(fd, F_GETFD) < 0);
    nodes.clear(); // The live settings file may reuse the descriptor.
    publish("REO_LINUX_RUMBLE=1\n");
    sample();
    CHECK(opened.size() == 2 && events.back().value == 1);
    publish("REO_LINUX_INPUT_DEVICE=keyboard\n");
    sample();
    CHECK(fcntl(nodes.begin()->first, F_GETFD) < 0);
}

struct Case {
    const char* name;
    std::function<void()> run;
    std::map<std::string, std::string> environment;
};
const std::vector<Case> cases = {
    {"keyboard defaults", keyboardDefaults, {}},
    {"gamepad buttons", gamepadButtons, {}},
    {"gamepad axes and triggers", gamepadAxes, {}},
    {"key overrides",
     keyOverrides,
     {{"REO_LINUX_KEYS", "290,0,88,257,87,68,83,65,51,52,49,50,82,69,32,81"},
      {"REO_LINUX_CAMERA_KEYS", "73,75,74,76"}}},
    {"short key list", malformedKeys, {{"REO_LINUX_KEYS", "290,0,88"}}},
    {"long key list",
     malformedKeys,
     {{"REO_LINUX_KEYS", "290,0,88,257,87,68,83,65,51,52,49,50,82,69,32,81,82"}}},
    {"key code out of range",
     malformedKeys,
     {{"REO_LINUX_KEYS", "290,0,88,257,87,68,83,65,51,52,49,50,82,69,32,349"}}},
    {"key code not a number",
     malformedKeys,
     {{"REO_LINUX_KEYS", "290,0,88,257,87,68,83,65,51,52,49,50,82,69,32,Q"}}},
    {"mouse buttons", mouseButtonsMapped, {{"REO_LINUX_MOUSE_BUTTONS", "14,11,16"}}},
    {"mouse unmapped by default", mouseButtonsIgnored, {}},
    {"malformed mouse buttons", mouseButtonsIgnored, {{"REO_LINUX_MOUSE_BUTTONS", "14,11"}}},
    {"pad mapping",
     padMapping,
     {{"REO_LINUX_PAD_MAPPING", "0,1,2,3,4,5,6,7,8,9,10,11,16,14,13,8"}}},
    {"stick overrides",
     stickOverrides,
     {{"REO_LINUX_SWAP_STICKS", "1"},
      {"REO_LINUX_INVERT_RIGHT_Y", "1"},
      {"REO_LINUX_DEADZONE", "90"}}},
    {"fullscreen shortcut", fullscreenShortcut, {}},
    {"mouse look", mouseLook, {}},
    {"mouse look with mapped buttons",
     mouseLookButtonsMapped,
     {{"REO_LINUX_MOUSE_BUTTONS", "14,11,16"}}},
    {"mouse look focus loss", mouseLookFocusLoss, {}},
    {"modern camera movement",
     cameraMovement,
     {{"REO_NATIVE_ROOM_CAMERA", "1"}, {"REO_CAMERA_MOD", "tps"}}},
    {"keyboard only", keyboardDevice, {{"REO_LINUX_INPUT_DEVICE", "keyboard"}}},
    {"second gamepad only", secondGamepad, {{"REO_LINUX_INPUT_DEVICE", "1"}}},
    {"rumble", rumblePlays, {}},
    {"rumble on identical gamepads", rumbleIdenticalPads, {{"REO_LINUX_INPUT_DEVICE", "1"}}},
    {"rumble without device ids", rumbleWithoutIds, {}},
    {"rumble unsupported", rumbleUnsupported, {}},
    {"rumble write error", rumbleWriteError, {}},
    {"rumble disabled", rumbleDisabled, {{"REO_LINUX_RUMBLE", "0"}}},
    {"live controls", liveControls, {}},
    {"live rumble", liveRumble, {}},
};

int runCase(const Case& test) {
    char directory[] = "/tmp/reo-linux-input-XXXXXX";
    if (!mkdtemp(directory))
        return 1;
    root = directory;
    setenv("REO_MACOS_LIVE_SETTINGS", (root + "/live-settings.txt").c_str(), 1);
    for (const auto& [name, value] : test.environment)
        setenv(name.c_str(), value.c_str(), 1);
    int result = 0;
    try {
        test.run();
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << test.name << ": " << error.what() << std::endl;
        result = 1;
    }
    std::filesystem::remove_all(directory);
    return result;
}
} // namespace

int main() {
    for (const char* name :
         {"REO_LINUX_KEYS", "REO_LINUX_CAMERA_KEYS", "REO_LINUX_MOUSE_BUTTONS",
          "REO_LINUX_PAD_MAPPING", "REO_LINUX_SWAP_STICKS", "REO_LINUX_INVERT_RIGHT_Y",
          "REO_LINUX_DEADZONE", "REO_LINUX_INPUT_DEVICE", "REO_LINUX_RUMBLE"})
        unsetenv(name);
    unsigned failed = 0;
    // linux_input.cpp keeps its configuration and rumble state, so every case has its own process.
    for (const auto& test : cases) {
        const pid_t child = fork();
        if (child == 0)
            _exit(runCase(test));
        int status = 0;
        if (child < 0 || waitpid(child, &status, 0) != child || status != 0) {
            std::cerr << "FAILED CASE " << test.name << " status=" << status << std::endl;
            ++failed;
        }
    }
    if (failed) {
        std::cerr << "FAIL " << failed << " of " << cases.size() << " Linux input cases\n";
        return 1;
    }
    std::cout << "PASS " << cases.size() << " Linux input cases\n";
}
