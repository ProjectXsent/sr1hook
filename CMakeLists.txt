cmake_minimum_required(VERSION 3.15)
project(SRHook VERSION 1.0 LANGUAGES CXX)

# SRHook patches fixed addresses inside the 32-bit GOG build of kain2.exe
# (Legacy of Kain: Soul Reaver), so it must be built as a 32-bit DLL.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
        "SRHook must be built for 32-bit x86.\n"
        "  MSVC : cmake -A Win32 ..\n"
        "  MinGW: cmake -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-i686.cmake ..")
endif()

option(SRHOOK_VERBOSE_LOG "Write applied patches to SRHook.log (the original build never wrote to it)" OFF)
option(SRHOOK_ASI         "Use the .asi extension for the output (for Ultimate ASI Loader style loaders)" OFF)

add_library(SRHook SHARED
    src/dllmain.cpp
    src/hooks.cpp
    src/hudfix.cpp
    src/widescreen.cpp
    src/input.cpp
    src/ini.cpp
    src/log.cpp
    src/patch_engine.cpp
    src/patches.cpp
    src/sdlpad.cpp
    src/video.cpp
    include/srhook/addresses.h
    include/srhook/hooks.h
    include/srhook/hudfix.h
    include/srhook/widescreen.h
    include/srhook/input.h
    include/srhook/ini.h
    include/srhook/log.h
    include/srhook/patch_engine.h
    include/srhook/patches.h
    include/srhook/sdlpad.h
)

# SDL3 (dynamic). Pass -DSDL3_DIR=<SDL3 VC package>/cmake
find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3-shared)
target_link_libraries(SRHook PRIVATE SDL3::SDL3-shared)
add_custom_command(TARGET SRHook POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3-shared> $<TARGET_FILE_DIR:SRHook>)

target_include_directories(SRHook PRIVATE include)
target_compile_features(SRHook PRIVATE cxx_std_17)

set_target_properties(SRHook PROPERTIES
    PREFIX ""                 # SRHook.dll, not libSRHook.dll (MinGW)
    OUTPUT_NAME "SRHook"
    POSITION_INDEPENDENT_CODE OFF
)
if(SRHOOK_ASI)
    set_target_properties(SRHook PROPERTIES SUFFIX ".asi")
endif()

target_compile_definitions(SRHook PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
    $<$<BOOL:${SRHOOK_VERBOSE_LOG}>:SRHOOK_VERBOSE_LOG=1>)

if(MSVC)
    # The original was built with the static CRT (/MT) so it has no VC runtime dependency.
    set_property(TARGET SRHook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(SRHook PRIVATE /W4 /GR-)
    target_compile_definitions(SRHook PRIVATE _HAS_EXCEPTIONS=0)
    # Load SDL3.dll on first use, not while SRHook itself is loading.
    target_link_options(SRHook PRIVATE /DELAYLOAD:SDL3.dll)
    target_link_libraries(SRHook PRIVATE delayimp)
else()
    target_compile_options(SRHook PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
    # Keep the DLL free of libgcc/libstdc++/winpthread runtime DLL dependencies.
    target_link_options(SRHook PRIVATE -static -static-libgcc -static-libstdc++
        -Wl,--exclude-all-symbols      # the original DLL has no exports
        -Wl,--image-base,0x10000000)   # same preferred base as the original
endif()
