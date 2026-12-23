# Native x86-64 development dependencies. No Windows archives are used on Linux.
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    message(FATAL_ERROR "The Linux port currently targets x86-64")
endif()
find_package(OpenGL REQUIRED COMPONENTS OpenGL GLX)
find_package(Threads REQUIRED)
set(PS2RECOMP_LIBS
    "${PS2RECOMP_BUILD}/ps2xRuntime/libps2_runtime.a"
    "${PS2RECOMP_BUILD}/_deps/raylib-build/raylib/libraylib.a"
    "${PS2RECOMP_BUILD}/_deps/fmt-build/libfmt.a"
    OpenGL::OpenGL OpenGL::GLX Threads::Threads ${CMAKE_DL_LIBS} rt m)
if(REO_BUILD_GPU_GS)
    find_package(X11 REQUIRED)
    target_compile_definitions(reo_parallel_backend_native PRIVATE REO_LINUX_XLIB_PRESENT=1)
    target_link_libraries(reo_parallel_backend_native PRIVATE X11::X11)
endif()
