# The native port (an edition that builds PORT) for one target, whose
# toolchain file is in cmake/: the game's C sources, which make build
# EDITION=port lists from target/ in FFT_PORT_SOURCES_FILE, and PSY-Z with
# SDL3 from the submodule external/psyz.
cmake_minimum_required(VERSION 3.21)
project(fft_port C CXX)

cmake_path(SET FFT_ROOT NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include(${FFT_PORT_SOURCES_FILE})
list(TRANSFORM FFT_PORT_SOURCES PREPEND "${FFT_ROOT}/")
list(TRANSFORM FFT_PORT_PENDING PREPEND "${FFT_ROOT}/")

# The port opens no window on Linux yet: SDL3 builds as a console build,
# without X11 and Wayland, whose libraries the image lacks (as it lacks the
# sound servers').
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(${FFT_ROOT}/external/psyz/psyz psyz)

# The game compiles as gnu89 with the project's headers alone, and as the
# PS1 build runs it: char unsigned and common symbols (the PS1 compiler's
# flags), signed overflow wrapping (the R3000's arithmetic), no strict
# aliasing (the code views one storage through several types), a null test
# kept after a read through its pointer (GCC 2.6.3 had no pass that deletes
# it; the game tests some pointers after reading through them, and a read
# through a null pointer reads the kernel area, which memory.c gives it)
# and, on Windows, GCC's bit-field layout, which the size asserts check.
# Each global is its PS1 address, a constant in the instruction, so the code
# is not position-independent (on Linux, GCC's default).
function(fft_port_game target)
    set_target_properties(${target} PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
    target_include_directories(${target} PRIVATE ${FFT_ROOT}/include)
    target_compile_definitions(${target} PRIVATE ${FFT_PORT_OPTIONS})
    target_compile_options(${target} PRIVATE
        -undef -nostdinc -funsigned-char -fwrapv -fno-strict-aliasing -fcommon
        -fno-delete-null-pointer-checks -fno-isolate-erroneous-paths-dereference)
    if(WIN32)
        target_compile_options(${target} PRIVATE -mno-ms-bitfields)
    else()
        target_compile_options(${target} PRIVATE -fno-pie)
    endif()
endfunction()

add_library(fft STATIC ${FFT_PORT_SOURCES})
fft_port_game(fft)

# The sources target/port.yaml lists, which do not compile yet: make build
# EDITION=port builds them apart and fails on one that compiles.
if(FFT_PORT_PENDING)
    add_library(fft_pending OBJECT EXCLUDE_FROM_ALL ${FFT_PORT_PENDING})
    fft_port_game(fft_pending)
endif()

# The traps make build EDITION=port writes from target/ once the game is
# compiled: one for each function a module names in a module never in RAM
# with it, called or taken by address.
add_library(fft_traps OBJECT EXCLUDE_FROM_ALL ${CMAKE_BINARY_DIR}/link/traps.c)
fft_port_game(fft_traps)

# The port's platform layer: the PS1's memory (memory.c) and the loader of
# the player's disc (loader.c), in C99 with the system's headers.
function(fft_port_platform target)
    set_target_properties(${target} PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(${target} PRIVATE -Wall)
    if(NOT WIN32)
        target_compile_options(${target} PRIVATE -fno-pie)
    endif()
endfunction()

add_library(fft_platform STATIC memory.c)
fft_port_platform(fft_platform)

# The loader reads the disc (disc.c), checks it with SHA-256 (sha256.c)
# against the table make build EDITION=port writes from target/
# (FFT_PORT_LOADER_TABLE), loads MAIN and gives each sector of the disc with
# the port's changes.
add_library(fft_loader STATIC disc.c sha256.c loader.c ${FFT_PORT_LOADER_TABLE})
fft_port_platform(fft_loader)

# A program of the port: the PS1's RAM lies at 2 GiB, which a 32-bit Windows
# program addresses only when large address aware, and it loads at a fixed
# base, which Linux gives a program that is not position-independent and
# Windows one without the dynamic base.
function(fft_port_program target)
    if(WIN32)
        target_link_options(${target} PRIVATE -Wl,--large-address-aware -Wl,--disable-dynamicbase)
    else()
        target_link_options(${target} PRIVATE -no-pie)
    endif()
endfunction()

# The test of memory.c, over the forms of memory access through a register
# in the game's objects, which make build EDITION=port writes to
# test/memory_forms.h.
add_executable(fft_memory_test EXCLUDE_FROM_ALL test/memory_test.c)
fft_port_platform(fft_memory_test)
target_include_directories(fft_memory_test PRIVATE ${CMAKE_BINARY_DIR}/test)
target_link_libraries(fft_memory_test PRIVATE fft_platform)
fft_port_program(fft_memory_test)

# The test of the loader, over a synthetic disc and the player's.
add_executable(fft_loader_test EXCLUDE_FROM_ALL test/loader_test.c)
fft_port_platform(fft_loader_test)
target_link_libraries(fft_loader_test PRIVATE fft_loader fft_platform)
fft_port_program(fft_loader_test)
