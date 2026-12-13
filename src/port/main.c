/* The port's program: maps the PS1's memory (memory.c), loads MAIN from the
 * player's disc into the PS1's RAM (loader.c) and calls the game's main
 * (reset.c) on the game's main thread (threads.c).
 *
 *   fft_port [--stop-at-main] [BIN]
 *
 * BIN is scus-94221.bin in the current directory when not given. With
 * --stop-at-main the program stops on the game's main thread where it would
 * call the game's main: a run over a disc whose data are not the game's (the
 * loader test's synthetic disc) goes on past it as those data lead, which
 * differs from one machine to another. The program ends with status 2 when
 * it cannot start (the memory, or the disc), 3 on a fault memory.c does not
 * do again or a thread threads.c cannot run, and 4 when the game reaches a
 * trap, a function the port has no body for yet or its first read of the
 * disc, which PSY-Z's CD asks of the port, or stops at its main (port_trap). */
#include <psyz/cd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loader.h"
#include "memory.h"
#include "program.h"
#include "threads.h"

/* A read of the disc, which PSY-Z's CD asks of the port: it does not give the
 * game the disc's sectors yet (D1). */
static int read_disc(struct PsyzCdRead* read) {
    char call[96];
    snprintf(call, sizeof call, "the game reads sector %u of the disc, which the port does not give it yet (D1)",
        read->sector);
    port_trap(call);
    return -1;
}

static int stop_at_main;

static int run_game(void) {
    if (stop_at_main) {
        port_trap("the game reaches its main, where --stop-at-main stops it");
    }
    fprintf(stderr, "port: the game's main starts\n");
    port_run_game();
    return 0;
}

int main(int argc, char** argv) {
    int arg = 1;
    if (arg < argc && strcmp(argv[arg], "--stop-at-main") == 0) {
        stop_at_main = 1;
        arg++;
    }
    const char* bin = arg < argc ? argv[arg++] : "scus-94221.bin";
    if (arg < argc) {
        fprintf(stderr, "usage: %s [--stop-at-main] [BIN]\n", argv[0]);
        return 2;
    }
    if (!port_memory_init()) {
        return 2;
    }
    port_memory_add_game_code(port_game_code_start, port_game_code_end);
    if (port_loader_start(bin, stderr) != 0) {
        return 2;
    }
    Psyz_CdSetReadCB(read_disc);
    port_thread_run_main(run_game);
    fprintf(stderr, "port: the game's main returned, which on the PS1 reaches a break\n");
    return 1;
}

void port_trap(const char* call) {
    fprintf(stderr, "port: %s\n", call);
    exit(4);
}
