# The native port (an edition that builds PORT) for one target, whose
# toolchain file is in cmake/: the game's C sources, which make build
# EDITION=port lists from target/ in FFT_PORT_SOURCES_FILE, and PSY-Z with
# SDL3 from the submodule external/psyz.
cmake_minimum_required(VERSION 3.21)
project(fft_port C CXX)

cmake_path(SET FFT_ROOT NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include(${FFT_PORT_SOURCES_FILE})
list(TRANSFORM FFT_PORT_SOURCES PREPEND "${FFT_ROOT}/")
list(TRANSFORM FFT_PORT_CHANGED_SOURCES PREPEND "${FFT_ROOT}/")
list(TRANSFORM FFT_PORT_PENDING PREPEND "${FFT_ROOT}/")

# The port opens no window yet (PSY-Z draws in software, main.c): on Linux
# SDL3 builds as a console build, without X11 and Wayland, whose libraries
# the image lacks (as it lacks the sound servers').
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
endif()
# The game's primitives and ordering tables have the PS1's layout, a tag of
# one word with a 24-bit address, which PSY-Z takes with PSYZ_PS1_PRIMS: every
# list lies in the RAM at 0x80000000 or on a stack of the game's code, which
# threads.c keeps past it, in the 16 MiB a 24-bit address reaches.
set(PSYZ_PS1_PRIMS ON CACHE BOOL "" FORCE)
add_subdirectory(${FFT_ROOT}/external/psyz/psyz psyz)

# The game compiles as gnu89 with the project's headers alone, and as the
# PS1 build runs it: char unsigned and common symbols (the PS1 compiler's
# flags), signed overflow wrapping (the R3000's arithmetic), no strict
# aliasing (the code views one storage through several types), a null test
# kept after a read through its pointer (GCC 2.6.3 had no pass that deletes
# it; the game tests some pointers after reading through them, and a read
# through a null pointer reads the kernel area, which memory.c gives it)
# and, on Windows, GCC's bit-field layout, which the size asserts check. Each
# call returns to its caller, as GCC 2.6.3 made no sibling calls: the return
# address names the function that calls (the replay's check, replay.c). A
# local the source leaves unset starts at 0, the same on every machine, where
# the PS1 has what its register or stack word last held: code that uses one
# sets the PS1's value under PORT (QUIRKS.md). Each
# division gives the R3000's result (divide.h). A call to an undeclared
# function fails, as make decl-check fails on one in the code the PS1 builds.
# Each global is its PS1 address, a constant in the instruction, so 32-bit code
# is not position-independent (on Linux, GCC's default).
#
# The game keeps addresses in 32-bit words, its own and the disc's, and its
# records hold pointers, so a 64-bit program's game code has 4-byte pointers
# (and 4-byte longs) too: GCC's x32 code, which is x86-64 code, assembled as
# any other of the program's objects. Its addresses must lie below 4 GiB,
# where the PS1's memory, the stacks of the game's code (threads.c) and the
# program are, and its calls to PSY-Z and the platform layer pass each
# argument as 64-bit code takes it, a pointer with its upper half zero. An
# instruction's address reaches 2 GiB up or down, so a global is relative to
# the instruction (-fPIE). The compiler aligns an array of 16 bytes or more to
# 16 for SSE, which the disc's data and the game's records do not keep: no
# SSE. A division pushes its divisor (divide.h), so nothing may lie below the
# stack pointer.
#
# On Windows mingw-w64's GCC writes that code as COFF objects itself, with
# the System V calling convention, the one it gives 4-byte pointers; the rest
# of the program has Microsoft's (bridge.h). There sizeof and the difference of
# two pointers have 8 bytes, not the PS1's 4: sizeof is made 4, and the build
# reads the compiler's first tree for the differences
# (checkPortPointerDifferences in tools/port_abi.go).
#
# The options the code compiles with follow the target.
function(fft_port_game target)
    set_target_properties(${target} PROPERTIES C_STANDARD 90 C_EXTENSIONS ON)
    target_include_directories(${target} PRIVATE ${FFT_ROOT}/include)
    target_compile_definitions(${target} PRIVATE ${ARGN})
    target_compile_options(${target} PRIVATE
        -undef -nostdinc -funsigned-char -fwrapv -fno-strict-aliasing -fcommon
        -fno-delete-null-pointer-checks -fno-isolate-erroneous-paths-dereference -fno-optimize-sibling-calls
        -fno-aggressive-loop-optimizations -ftrivial-auto-var-init=zero
        -include ${CMAKE_CURRENT_SOURCE_DIR}/divide.h
        -Werror=implicit-function-declaration)
    if(WIN32)
        target_compile_options(${target} PRIVATE -mno-ms-bitfields)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_compile_definitions(${target} PRIVATE PORT_X86_64)
            target_compile_options(${target} PRIVATE -mx32 -mabi=sysv -mcmodel=small -mno-sse -mno-red-zone)
            target_compile_options(${target} PRIVATE "-Dsizeof=(unsigned)sizeof" -fdump-tree-original)
        endif()
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_compile_definitions(${target} PRIVATE PORT_X86_64)
        target_compile_options(${target} PRIVATE -mx32 -Wa,--64 -fPIE -mno-sse -mno-red-zone)
    else()
        target_compile_options(${target} PRIVATE -fno-pie)
    endif()
endfunction()

add_library(fft STATIC ${FFT_PORT_SOURCES})
fft_port_game(fft ${FFT_PORT_OPTIONS})

# The sources an option of the Developer's Cut changes, a second time, as the
# original game has them: with PORT alone. The program holds both versions
# and a switch picks one of each function at run time (changes.c).
if(FFT_PORT_CHANGED_SOURCES)
    add_library(fft_original STATIC ${FFT_PORT_CHANGED_SOURCES})
    fft_port_game(fft_original PORT)
endif()

# The sources target/port.yaml lists, which do not compile yet: make build
# EDITION=port builds them apart and fails on one that compiles.
if(FFT_PORT_PENDING)
    add_library(fft_pending OBJECT EXCLUDE_FROM_ALL ${FFT_PORT_PENDING})
    fft_port_game(fft_pending ${FFT_PORT_OPTIONS})
endif()

# The traps and stops make build EDITION=port writes from target/ once the
# game is compiled: a trap for each function a module names in a module
# never in RAM with it, called or taken by address, and a stop for each
# function the port has no body for yet.
add_library(fft_traps OBJECT EXCLUDE_FROM_ALL ${CMAKE_BINARY_DIR}/link/traps.c)
fft_port_game(fft_traps ${FFT_PORT_OPTIONS})

# The port's platform layer: the PS1's memory (memory.c), the game's threads
# (threads.c), the reset (reset.c), the R3000's divisions (divide.c), the
# functions PSY-Z calls back on 64-bit Windows (bridge.c), the loader of the
# player's disc (loader.c) and the program's main (main.c), in C99 with the system's
# headers and what they give the game's code (include/fft/port.h). In a 64-bit
# program it reaches the game's globals as the game's code does (-fPIE).
function(fft_port_platform target)
    set_target_properties(${target} PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${FFT_ROOT}/include)
    target_compile_options(${target} PRIVATE -Wall)
    if(NOT WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_compile_options(${target} PRIVATE -fPIE)
    elseif(NOT WIN32)
        target_compile_options(${target} PRIVATE -fno-pie)
    endif()
endfunction()

# This library does not see PSY-Z's headers, whose setjmp.h (the PS1's) would
# hide the system's from reset.c.
add_library(fft_platform STATIC bridge.c divide.c memory.c reset.c threads.c)
fft_port_platform(fft_platform)

# The loader reads the disc (disc.c), checks it with SHA-256 (sha256.c)
# against the table make build EDITION=port writes from target/
# (FFT_PORT_LOADER_TABLE), loads MAIN and gives each sector of the disc with
# the port's changes. The switches of the Developer's Cut's changes
# (changes.c), which turn its data edits and the changed functions on and off,
# come from target/ too (FFT_PORT_SWITCHES).
add_library(fft_loader STATIC changes.c disc.c sha256.c loader.c ${FFT_PORT_LOADER_TABLE} ${FFT_PORT_SWITCHES})
fft_port_platform(fft_loader)

# A program of the port: the PS1's RAM lies at 2 GiB, which a 32-bit Windows
# program addresses only when large address aware, and it loads at a fixed
# base, which Linux gives a program that is not position-independent and
# Windows one without the dynamic base. On Windows it links the compiler's
# libraries in, so that it needs only the system's. A 64-bit program's
# base is 0x20000000: within 2 GiB of the PS1's RAM, which an instruction
# reaches, and above the scratchpad (0x1F800000), so that the heap, which
# Linux starts up to 1 GiB past the program's end, never holds its address.
function(fft_port_program target)
    if(WIN32)
        target_link_options(${target} PRIVATE -static -Wl,--disable-dynamicbase)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_link_options(${target} PRIVATE -Wl,--image-base=0x20000000 -Wl,--disable-high-entropy-va)
        else()
            target_link_options(${target} PRIVATE -Wl,--large-address-aware)
        endif()
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        target_link_options(${target} PRIVATE -no-pie -Wl,-Ttext-segment=0x20000000)
    else()
        target_link_options(${target} PRIVATE -no-pie)
    endif()
endfunction()

# The probes of the types both the game's code and PSY-Z define: one with
# the headers of include/psx and the game's flags, one with PSY-Z's headers
# and its own, each with every type in its debug information, which make
# build EDITION=port writes to abi/ and whose layouts it compares. Each is a
# shared library, linked so that its debug information's relocations are
# resolved, with no code.
add_library(fft_abi_game SHARED EXCLUDE_FROM_ALL ${CMAKE_BINARY_DIR}/abi/game.c)
fft_port_game(fft_abi_game ${FFT_PORT_OPTIONS})
add_library(fft_abi_psyz SHARED EXCLUDE_FROM_ALL ${CMAKE_BINARY_DIR}/abi/psyz.c)
target_link_libraries(fft_abi_psyz PRIVATE psyz)
foreach(probe IN ITEMS fft_abi_game fft_abi_psyz)
    set_target_properties(${probe} PROPERTIES PREFIX "")
    target_compile_options(${probe} PRIVATE -g -fno-eliminate-unused-debug-types)
endforeach()

# The test of memory.c, over the forms of memory access through a register
# in the game's objects, which make build EDITION=port writes to
# test/memory_forms.h.
add_executable(fft_memory_test EXCLUDE_FROM_ALL test/memory_test.c)
fft_port_platform(fft_memory_test)
target_include_directories(fft_memory_test PRIVATE ${CMAKE_BINARY_DIR}/test)
target_link_libraries(fft_memory_test PRIVATE fft_platform)
fft_port_program(fft_memory_test)

# The test of the port's C of what the game has in assembly: the twins of the
# routines and the C functions that hold some, and the Psy-Q libraries' C the
# port compiles (link/twins.rsp, the copies of their objects), and the GTE
# operations and the divisions, each against the PS1's words, which make build
# EDITION=port writes to test/twin_code.h; and of the reset. The functions those call that
# need PSY-Z's GPU, its drive or the console go to the test's recorder
# (--wrap).
add_library(fft_twin_operations OBJECT EXCLUDE_FROM_ALL test/gte_operations.c test/divisions.c)
fft_port_game(fft_twin_operations ${FFT_PORT_OPTIONS})
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    set_property(SOURCE test/gte_operations.c PROPERTY COMPILE_OPTIONS -include ${CMAKE_CURRENT_SOURCE_DIR}/test/gte_bridges.h)
endif()
add_executable(fft_twin_test EXCLUDE_FROM_ALL test/twin_test.c ${CMAKE_BINARY_DIR}/link/twin_bridges.c $<TARGET_OBJECTS:fft_twin_operations>)
fft_port_platform(fft_twin_test)
target_include_directories(fft_twin_test PRIVATE ${CMAKE_BINARY_DIR}/test)
target_link_options(fft_twin_test PRIVATE @${CMAKE_BINARY_DIR}/link/twins.rsp ${CMAKE_BINARY_DIR}/link/globals.ld
    "LINKER:--wrap=ClearOTagR,--wrap=DrawOTag,--wrap=GetGraphType,--wrap=GetVideoMode,--wrap=LoadClut2"
    "LINKER:--wrap=LoadTPage,--wrap=PutDispEnv,--wrap=PutDrawEnv,--wrap=ResetGraph,--wrap=SetDispMask,--wrap=printf"
    "LINKER:--wrap=CdControl,--wrap=CdDataCallback,--wrap=CdReadyCallback")
set_property(TARGET fft_twin_test PROPERTY LINK_DEPENDS ${CMAKE_BINARY_DIR}/link/twins.rsp ${CMAKE_BINARY_DIR}/link/globals.ld)
target_link_libraries(fft_twin_test PRIVATE fft_platform psyz)
fft_port_program(fft_twin_test)

# The test of the loader, over a synthetic disc and the player's.
add_executable(fft_loader_test EXCLUDE_FROM_ALL test/loader_test.c)
fft_port_platform(fft_loader_test)
target_link_libraries(fft_loader_test PRIVATE fft_loader fft_platform)
fft_port_program(fft_loader_test)

# The program: its main (main.c), a run's script (run.c), the replay of an
# emulator's trace (replay.c), its settings (settings.c), and what make
# build EDITION=port writes from target/ once the game is compiled: the
# copies of the game's functions (link/objects.rsp, rewritten whenever a copy
# is), each row's function, the jumps to the versions and the marks around
# the game's code (link/native.c), the traps and stops (link/traps.c) and the globals at
# their PS1 addresses (link/globals.ld, a script that adds to the linker's
# own).
add_executable(fft_port EXCLUDE_FROM_ALL main.c replay.c run.c settings.c ${CMAKE_BINARY_DIR}/link/native.c ${CMAKE_BINARY_DIR}/link/bridges.c $<TARGET_OBJECTS:fft_traps>)
fft_port_platform(fft_port)
target_link_options(fft_port PRIVATE @${CMAKE_BINARY_DIR}/link/objects.rsp ${CMAKE_BINARY_DIR}/link/globals.ld)
set_property(TARGET fft_port PROPERTY LINK_DEPENDS ${CMAKE_BINARY_DIR}/link/objects.rsp ${CMAKE_BINARY_DIR}/link/globals.ld)
target_link_libraries(fft_port PRIVATE fft_loader fft_platform psyz)
fft_port_program(fft_port)
