# Native x86-64 development dependencies. No Windows archives are used on Linux.
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    message(FATAL_ERROR "The Linux port currently targets x86-64")
endif()
add_compile_options(-msse4.1)
find_package(OpenGL REQUIRED COMPONENTS OpenGL GLX)
find_package(Threads REQUIRED)
set(PS2RECOMP_LIBS
    "${PS2RECOMP_BUILD}/ps2xRuntime/libps2_runtime.a"
    "${PS2RECOMP_BUILD}/_deps/raylib-build/raylib/libraylib.a"
    "${PS2RECOMP_BUILD}/_deps/fmt-build/libfmt.a"
    OpenGL::OpenGL OpenGL::GLX Threads::Threads ${CMAKE_DL_LIBS} rt m)
