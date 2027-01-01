# Linux input checks

From the repository root, with a C++20 compiler and the GLFW 3.3 or newer headers:

```sh
clang++ -std=c++20 -O2 -U_FORTIFY_SOURCE tools/linux_input_check/main.cpp runtime/input/linux_input.cpp -o /tmp/reo-linux-input-check
/tmp/reo-linux-input-check
```

The check links `runtime/input/linux_input.cpp` against simulated GLFW calls and redirects `/dev/input` and `/sys/class/input` to a temporary directory, so it needs no window, controller or game data. Each case runs in its own process because the runtime keeps its configuration and rumble state.

It covers the default keys, mouse look and the movement keys of the modern camera, mouse buttons, gamepad buttons, sticks, triggers and dead zone, focus loss, the key, mouse, camera, mapping, stick and device overrides, malformed key and mouse lists, changes published in the live settings file while the game runs, and rumble: which evdev node is chosen, motor strengths, refresh, stop, unplugging and errors. It does not establish that a physical controller works.
