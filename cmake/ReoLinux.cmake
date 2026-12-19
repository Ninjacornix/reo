# Native Linux x86-64 development dependencies (tools/linux/build.py). No Windows
# archives are used on Linux. Presentation goes through Vulkan on an X11 window
# (XWayland on Wayland desktops); raylib's bundled GLFW loads X11 at run time.
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
    message(FATAL_ERROR "The Linux port currently targets x86-64")
endif()
find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
# Game controllers (runtime/input/linux_input.cpp): SDL2's controller database and rumble.
find_library(REO_SDL2_LIBRARY NAMES SDL2 SDL2-2.0 REQUIRED)
set(PS2RECOMP_LIBS
    "${PS2RECOMP_BUILD}/ps2xRuntime/libps2_runtime.a"
    "${PS2RECOMP_BUILD}/_deps/raylib-build/raylib/libraylib.a"
    "${PS2RECOMP_BUILD}/_deps/fmt-build/libfmt.a"
    "${REO_SDL2_LIBRARY}" X11::X11 Threads::Threads ${CMAKE_DL_LIBS} m)
# Modern camera: a Release build of game/native (room camera, analog control and input
# owners and their dependencies). Empty builds the game without the camera.
set(REO_LINUX_NATIVE_DIR "" CACHE PATH "game/native build linked for the modern camera")
foreach(_reo_linux_library IN ITEMS
        "${PS2RECOMP_BUILD}/ps2xRuntime/libps2_runtime.a"
        "${PS2RECOMP_BUILD}/_deps/raylib-build/raylib/libraylib.a"
        "${PS2RECOMP_BUILD}/_deps/fmt-build/libfmt.a")
    if(NOT EXISTS "${_reo_linux_library}")
        message(FATAL_ERROR "PS2Recomp library missing (build ps2_runtime first): ${_reo_linux_library}")
    endif()
endforeach()
if(REO_BUILD_GPU_GS)
    target_compile_definitions(reo_parallel_backend_native PRIVATE REO_LINUX_XLIB_PRESENT=1)
    target_link_libraries(reo_parallel_backend_native PRIVATE X11::X11)
    target_compile_features(reo_parallel_backend_native PRIVATE cxx_std_20)
endif()
