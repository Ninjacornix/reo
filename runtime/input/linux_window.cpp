#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <X11/Xlib.h>
#include <cstdio>

// Declared here because glfw3native.h needs Xrandr.h, which the Linux build kit does not include.
extern "C" Display* glfwGetX11Display(void);
extern "C" Window glfwGetX11Window(GLFWwindow* window);

// Ctrl+Enter, detected in linux_input.cpp on the window thread. The window manager owns the
// fullscreen state, so it restores the previous size, position or maximized state by itself, and
// the shortcut stays right when fullscreen was changed from the window manager.
void reoLinuxToggleFullscreen(void* glfwWindow) {
    Display* display = glfwGetX11Display();
    const Window window = glfwGetX11Window(static_cast<GLFWwindow*>(glfwWindow));
    if (!display || !window)
        return;
    constexpr long toggle = 2, application = 1; // _NET_WM_STATE_TOGGLE and the source indication.
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = window;
    event.xclient.message_type = XInternAtom(display, "_NET_WM_STATE", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = toggle;
    event.xclient.data.l[1] = long(XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False));
    event.xclient.data.l[3] = application;
    XSendEvent(display, DefaultRootWindow(display), False,
               SubstructureNotifyMask | SubstructureRedirectMask, &event);
    XFlush(display);
    std::fprintf(stderr, "[HOST-WINDOW] fullscreen toggled (Ctrl+Enter)\n");
}
