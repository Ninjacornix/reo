#pragma once
#include "input.h"

namespace reo::linux_input {
// Capture GLFW gamepad, keyboard and focus state on the window thread, then consume a copied
// snapshot from the pad worker. No GLFW calls run on the pad worker.
void capture(void* glfwWindow);
DualShock2State read(int port, bool keyboard = true);
} // namespace reo::linux_input

// Called by PS2Recomp's Linux ps2PresentationWindow on the window thread, once per frame.
void reoLinuxInputCapture(void* glfwWindow);
// Ask the window manager to toggle fullscreen (linux_window.cpp). Weak, so the input checks link
// without X11.
void reoLinuxToggleFullscreen(void* glfwWindow) __attribute__((weak));
