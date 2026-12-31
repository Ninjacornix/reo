#pragma once
#include "input.h"

namespace reo::linux_input {
// Capture GLFW gamepad, keyboard and focus state on the window thread, then consume a copied
// snapshot from the pad worker. No GLFW calls run on the pad worker.
void capture(void* glfwWindow);
DualShock2State read(int port, bool keyboard = true);
// Motor speeds from the game (large in the low 16 bits, small in the high 16 bits), stored for
// the window thread to play on the port 0 gamepad.
void rumble(uint32_t motors);
} // namespace reo::linux_input

// Called by PS2Recomp's Linux ps2PresentationWindow on the window thread, once per frame.
void reoLinuxInputCapture(void* glfwWindow);
// Ask the window manager to toggle fullscreen (linux_window.cpp). Weak, so the input checks link
// without X11.
void reoLinuxToggleFullscreen(void* glfwWindow) __attribute__((weak));
// Mouse look for the modern camera, called by room_camera_adapter.cpp from the game thread. They
// replace the weak stubs in PS2Recomp's Win32ModalRender.cpp.
void ps2HostSetMouseLook(bool enabled);
bool ps2HostTakeMouseDelta(int* dx, int* dy, int* wheel);
unsigned ps2HostMouseButtons();
