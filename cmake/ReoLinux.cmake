# Native x86-64 development dependencies. No Windows archives are used on Linux.
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    message(FATAL_ERROR "The Linux port currently targets x86-64")
endif()
add_compile_options(-msse4.1)
find_package(OpenGL REQUIRED COMPONENTS OpenGL GLX)
find_package(Threads REQUIRED)
# linux_window.cpp uses Xlib for Ctrl+Enter even in software-only builds.
find_package(X11 REQUIRED)
# PS2Recomp builds libps2_runtime.a with IPO, so its objects are LLVM bitcode that GNU ld cannot read.
add_link_options(-fuse-ld=lld)
set(PS2RECOMP_LIBS
    "${PS2RECOMP_BUILD}/ps2xRuntime/libps2_runtime.a"
    "${PS2RECOMP_BUILD}/_deps/raylib-build/raylib/libraylib.a"
    "${PS2RECOMP_BUILD}/_deps/fmt-build/libfmt.a"
    OpenGL::OpenGL OpenGL::GLX X11::X11 Threads::Threads ${CMAKE_DL_LIBS} rt m)
if(REO_BUILD_GPU_GS)
    target_compile_definitions(reo_parallel_backend_native PRIVATE REO_LINUX_XLIB_PRESENT=1)
    target_link_libraries(reo_parallel_backend_native PRIVATE X11::X11)
endif()
