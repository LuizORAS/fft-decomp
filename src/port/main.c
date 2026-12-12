/* The port's program: maps the PS1's memory (memory.c), loads MAIN from the
 * player's disc into the PS1's RAM (loader.c) and calls the game's main
 * (reset.c) on the game's main thread (threads.c).
 *
 *   fft_port [BIN]
 *
 * BIN is scus-94221.bin in the current directory when not given. The program
 * ends with status 2 when it cannot start (the memory, or the disc), 3 on a
 * fault memory.c does not do again or a thread threads.c cannot run, and 4
 * when the game reaches a trap or a function the port has no body for yet
 * (port_trap). */
#include <stdio.h>
#include <stdlib.h>

#include "loader.h"
#include "memory.h"
#include "program.h"
#include "threads.h"

static int run_game(void) {
    fprintf(stderr, "port: the game's main starts\n");
    port_run_game();
    return 0;
}

int main(int argc, char** argv) {
    const char* bin = argc > 1 ? argv[1] : "scus-94221.bin";
    if (argc > 2) {
        fprintf(stderr, "usage: %s [BIN]\n", argv[0]);
        return 2;
    }
    if (!port_memory_init()) {
        return 2;
    }
    port_memory_add_game_code(port_game_code_start, port_game_code_end);
    if (port_loader_start(bin, stderr) != 0) {
        return 2;
    }
    port_thread_run_main(run_game);
    fprintf(stderr, "port: the game's main returned, which on the PS1 reaches a break\n");
    return 1;
}

void port_trap(const char* call) {
    fprintf(stderr, "port: %s\n", call);
    exit(4);
}
