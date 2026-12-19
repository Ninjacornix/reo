// Window-thread bridge for the native Linux build (runtime patch 0138).
// raylib's GetWindowHandle() returns the GLFW window on Linux; the Vulkan Xlib
// presenter attaches to the X11 window id, which this returns. Input is captured
// here because the runtime calls it once per presented frame, right after
// PollInputEvents, on the window thread (as reoMetalLayerForWindow does on macOS).
#include "../../../runtime/input/linux_input.h"
#include <cstdint>
#include <cstdio>

extern "C" unsigned long glfwGetX11Window(void* window);

void* reoLinuxPresentationWindow(void* glfwWindow, int, int) {
    if (!glfwWindow)
        return nullptr;
    reo::linux_input::capture();
    const unsigned long window = glfwGetX11Window(glfwWindow);
    static bool reported = false;
    if (!window && !reported) {
        reported = true;
        std::fprintf(stderr, "[PRESENT-LINUX] No X11 window: GLFW is not using X11 (set GLFW_PLATFORM_X11 before glfwInit)\n");
    }
    return reinterpret_cast<void*>(static_cast<uintptr_t>(window));
}
