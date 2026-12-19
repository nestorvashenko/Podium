cmake_minimum_required(VERSION 3.16)
project(Podium LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# OpenSSL is required on Linux for the firmware decryption path, but on
# Windows (and platforms without a packaged OpenSSL) we fall back to a
# built-in portable implementation in cpp/platform/portable_*.  
find_package(OpenSSL QUIET)
find_package(ZLIB REQUIRED)
find_package(CURL QUIET)

# --- Core library -----------------------------------------------------------
# Sources are collected from the port tree so newly ported modules join the
# build without touching this file.  main.cpp and the tests are excluded.
file(GLOB_RECURSE PODIUM_ALL_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/cpp/*.cpp")
list(FILTER PODIUM_ALL_SOURCES EXCLUDE REGEX "/cpp/main\\.cpp$")
list(FILTER PODIUM_ALL_SOURCES EXCLUDE REGEX "/cpp/tests/")
# The frontend needs SDL2 headers; keep it out of the headless core library.
list(FILTER PODIUM_ALL_SOURCES EXCLUDE REGEX "/cpp/ui/")

add_library(podium_core STATIC ${PODIUM_ALL_SOURCES})

# --- Dynarmic (A32 JIT backend for the emulator) ----------------------------
# Dynarmic lives at /tmp/opencode/dynarmic by default; point the cache
# variable PODIUM_DYNAVMIC_DIR elsewhere to use another checkout. When absent
# the build continues interpreter-only.  Dynarmic is AArch64/x86-64 Unix-side
# only right now; Windows targets build interpreter-only unless the user
# supplies a dynarmic checkout.
if(UNIX AND NOT WIN32)
    set(PODIUM_DYNAVMIC_DIR "/tmp/opencode/dynarmic" CACHE PATH "Dynarmic source tree")
else()
    set(PODIUM_DYNAVMIC_DIR "" CACHE PATH "Dynarmic source tree")
endif()
if (EXISTS "${PODIUM_DYNAVMIC_DIR}/CMakeLists.txt")
    set(DYNARMIC_FRONTENDS "A32" CACHE STRING "Dynarmic frontends to enable" FORCE)
    set(DYNARMIC_TESTS OFF)
    set(DYNARMIC_WARNINGS_AS_ERRORS OFF)
    set(BUILD_TESTING OFF)
    add_subdirectory(${PODIUM_DYNAVMIC_DIR} ${CMAKE_BINARY_DIR}/dynarmic)
    target_link_libraries(podium_core PUBLIC dynarmic)
    target_compile_definitions(podium_core PUBLIC PODIUM_HAVE_DYNAVMIC=1)
    message(STATUS "Dynarmic JIT backend enabled (A32 frontend)")
else()
    message(STATUS "Dynarmic not found at ${PODIUM_DYNAVMIC_DIR}; building interpreter only")
endif()

target_include_directories(podium_core PUBLIC
    cpp
    cpp/shared
    cpp/platform
    cpp/emulator
    cpp/emulator/boot
    cpp/emulator/display
    cpp/emulator/input
    cpp/emulator/interrupts
    cpp/emulator/platform
    cpp/emulator/session
    cpp/emulator/timers
    cpp/firmware
    cpp/firmware/boot
    cpp/firmware/download
    cpp/firmware/models
    cpp/firmware/parsing
    cpp/firmware/rootfs
    cpp/firmware/storage
    cpp/app
    cpp/ui
)

target_compile_options(podium_core PRIVATE -Wall -Wextra)
target_link_libraries(podium_core PUBLIC ZLIB::ZLIB)
if(OpenSSL_FOUND)
    target_link_libraries(podium_core PUBLIC OpenSSL::Crypto)
    target_compile_definitions(podium_core PUBLIC PODIUM_HAVE_OPENSSL=1)
else()
    target_compile_definitions(podium_core PUBLIC PODIUM_HAVE_OPENSSL=0)
endif()
if(CURL_FOUND)
    target_link_libraries(podium_core PUBLIC CURL::libcurl)
    target_compile_definitions(podium_core PUBLIC PODIUM_HAVE_CURL=1)
endif()
find_package(Threads REQUIRED)
target_link_libraries(podium_core PUBLIC Threads::Threads)

# --- Tests ------------------------------------------------------------------
option(BUILD_TESTS "Build unit tests" ON)
if(BUILD_TESTS)
    enable_testing()
    file(GLOB PODIUM_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cpp/tests/*.cpp")
    foreach(source ${PODIUM_TEST_SOURCES})
        get_filename_component(target ${source} NAME_WE)
        add_executable(${target} ${source})
        target_link_libraries(${target} PRIVATE podium_core)
        add_test(NAME ${target} COMMAND ${target})
    endforeach()
endif()

# --- Cross-platform frontend ------------------------------------------------
# SDL2 + SDL2_ttf replace SwiftUI/UIKit/Metal.  The library and tests still
# build without them, which keeps CI on machines without a GUI simple.
find_package(SDL2 QUIET)
find_package(SDL2_ttf QUIET)
if(SDL2_ttf_FOUND AND TARGET SDL2_ttf::SDL2_ttf)
    set(SDL2_TTF_LIBRARIES SDL2_ttf::SDL2_ttf)
    set(SDL2_TTF_INCLUDE_DIRS "")
elseif(SDL2_ttf_FOUND AND TARGET SDL2_ttf::SDL2_ttf-static)
    set(SDL2_TTF_LIBRARIES SDL2_ttf::SDL2_ttf-static)
    set(SDL2_TTF_INCLUDE_DIRS "")
endif()

if(NOT SDL2_FOUND)
    find_path(SDL2_INCLUDE_DIR SDL.h PATH_SUFFIXES SDL2)
    find_library(SDL2_LIBRARY NAMES SDL2)
    if(SDL2_INCLUDE_DIR AND SDL2_LIBRARY)
        set(SDL2_FOUND TRUE)
        set(SDL2_INCLUDE_DIRS ${SDL2_INCLUDE_DIR})
        set(SDL2_LIBRARIES ${SDL2_LIBRARY})
    endif()
endif()
if(NOT SDL2_ttf_FOUND)
    find_path(SDL2_TTF_INCLUDE_DIR SDL_ttf.h PATH_SUFFIXES SDL2)
    find_library(SDL2_TTF_LIBRARY NAMES SDL2_ttf)
    if(SDL2_TTF_INCLUDE_DIR AND SDL2_TTF_LIBRARY)
        set(SDL2_ttf_FOUND TRUE)
        set(SDL2_TTF_INCLUDE_DIRS ${SDL2_TTF_INCLUDE_DIR})
        set(SDL2_TTF_LIBRARIES ${SDL2_TTF_LIBRARY})
    endif()
endif()

option(BUILD_FRONTEND "Build the SDL2 frontend" ON)
if(BUILD_FRONTEND AND SDL2_FOUND)
    add_executable(podium cpp/main.cpp cpp/ui/sdl2_frontend.cpp)
    if(SDL2_ttf_FOUND)
        target_compile_definitions(podium PRIVATE PODIUM_HAVE_SDL_TTF=1)
    endif()
    # SDL2main (Windows) expects `SDL_main` as the entry; everywhere else we
    # keep plain `main`.
    if(WIN32)
        target_compile_definitions(podium PRIVATE PODIUM_MAIN_NAME=SDL_main)
    else()
        target_compile_definitions(podium PRIVATE PODIUM_MAIN_NAME=main)
    endif()
    target_include_directories(podium PRIVATE
        ${SDL2_INCLUDE_DIRS} ${SDL2_TTF_INCLUDE_DIRS})
    target_link_libraries(podium PRIVATE podium_core ${SDL2_LIBRARIES} ${SDL2_TTF_LIBRARIES})

    # GuestTools blobs the first-boot root filesystem recipe needs.
    foreach(resource keybag_bootstrap.bin podium_syncd.bin first_boot_state.plist boot_read_files.txt)
        configure_file(
            ${CMAKE_CURRENT_SOURCE_DIR}/Podium/Resources/GuestTools/${resource}
            ${CMAKE_CURRENT_BINARY_DIR}/Resources/${resource} COPYONLY)
    endforeach()

    # Ship a font when one is available on the build machine.
    foreach(font_path
            /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf
            /usr/share/fonts/dejavu/DejaVuSans.ttf)
        if(EXISTS ${font_path})
            configure_file(${font_path} ${CMAKE_CURRENT_BINARY_DIR}/Resources/DejaVuSans.ttf COPYONLY)
            break()
        endif()
    endforeach()
else()
    message(STATUS "SDL2/SDL2_ttf not found — building the core and tests only")
endif()
