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
# aliasing (the code views one storage through several types) and, on
# Windows, GCC's bit-field layout, which the size asserts check. Each global
# is its PS1 address, a constant in the instruction, so the code is not
# position-independent (on Linux, GCC's default).
function(fft_port_game target)
    set_target_properties(${target} PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
    target_include_directories(${target} PRIVATE ${FFT_ROOT}/include)
    target_compile_definitions(${target} PRIVATE ${FFT_PORT_OPTIONS})
    target_compile_options(${target} PRIVATE
        -undef -nostdinc -funsigned-char -fwrapv -fno-strict-aliasing -fcommon)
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
