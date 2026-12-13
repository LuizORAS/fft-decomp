/* The port's program: maps the PS1's memory (memory.c), loads MAIN from the
 * player's disc into the PS1's RAM (loader.c) and calls the game's main
 * (reset.c) on the game's main thread (threads.c), on PSY-Z's counted clock:
 * each VSync of the game is one frame of the console's time, and no time
 * passes between two. PSY-Z draws in software, into a VRAM of its own, and
 * opens no window.
 *
 *   fft_port [--stop-at-main | --stop-at FUNCTION] [--frames N] [--tap BUTTONS] [--shot FILE] [BIN]
 *
 * BIN is scus-94221.bin in the current directory when not given; the game
 * reads its sectors through PSY-Z's CD, which asks the loader for them. With
 * --stop-at-main the program stops on the game's main thread where it would
 * call the game's main: a run over a disc whose data are not the game's (the
 * loader test's synthetic disc) goes on past it as those data lead, which
 * differs from one machine to another. With --stop-at it stops where the game
 * calls FUNCTION, a function row's name or MODULE.NAME; with --frames once the
 * game has shown N frames; with --tap it taps BUTTONS on the first pad; with
 * --shot it writes the picture the TV shows where it ends, as PNG (run.h).
 * The program ends with status 2 when it cannot start (the memory, the disc,
 * the renderer or an option), 3 on a fault memory.c does not do again or a thread
 * threads.c cannot run, 4 when the game reaches a trap, a function the port
 * has no body for yet or where it stops (port_trap), and 5 at --frames. */
#include <psyz/cd.h>
#include <psyz/clock.h>
#include <psyz/video.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "loader.h"
#include "memory.h"
#include "program.h"
#include "run.h"
#include "threads.h"

/* A read of the disc, which PSY-Z's CD asks of the port: the sector as the
 * loader gives it. */
static int read_disc(struct PsyzCdRead* read) {
    return port_loader_sector(read->sector, read->buffer) == 0 ? (int)read->size : -1;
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

static int usage(const char* program) {
    fprintf(stderr,
        "usage: %s [--stop-at-main | --stop-at FUNCTION] [--frames N] [--tap BUTTONS] [--shot FILE] [BIN]\n", program);
    return 2;
}

int main(int argc, char** argv) {
    const char* stop_at = NULL;
    const char* taps = NULL;
    const char* bin = "scus-94221.bin";
    unsigned long frames = 0;
    int arg, have_bin = 0;
    for (arg = 1; arg < argc; arg++) {
        if (strcmp(argv[arg], "--stop-at-main") == 0 && !stop_at) {
            stop_at_main = 1;
        } else if (strcmp(argv[arg], "--stop-at") == 0 && arg + 1 < argc && !stop_at_main) {
            stop_at = argv[++arg];
        } else if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) {
            char* end;
            frames = strtoul(argv[++arg], &end, 10);
            if (*end || !frames) {
                return usage(argv[0]);
            }
        } else if (strcmp(argv[arg], "--tap") == 0 && arg + 1 < argc) {
            taps = argv[++arg];
        } else if (strcmp(argv[arg], "--shot") == 0 && arg + 1 < argc) {
            port_run_set_shot(argv[++arg]);
        } else if (argv[arg][0] != '-' && !have_bin) {
            bin = argv[arg];
            have_bin = 1;
        } else {
            return usage(argv[0]);
        }
    }
    if (!port_memory_init()) {
        return 2;
    }
    port_memory_add_game_code(port_game_code_start, port_game_code_end);
    if (port_loader_start(bin, stderr) != 0) {
        return 2;
    }
    if ((stop_at && port_run_stop_at(stop_at) != 0) || (taps && port_run_tap(taps) != 0)) {
        return 2;
    }
    port_run_set_frames((unsigned int)frames);
    if (Psyz_VideoSetHeadless() != 0) {
        fprintf(stderr, "port: PSY-Z's renderer cannot draw in software\n");
        return 2;
    }
    Psyz_ClockSetCounted();
    Psyz_CdSetReadCB(read_disc);
    port_run_start();
    port_thread_run_main(run_game);
    fprintf(stderr, "port: the game's main returned, which on the PS1 reaches a break\n");
    return 1;
}

void port_trap(const char* call) {
    fprintf(stderr, "port: %s\n", call);
    port_run_shot();
    exit(4);
}
