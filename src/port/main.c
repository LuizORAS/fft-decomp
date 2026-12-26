/* The port's program: maps the PS1's memory (memory.c), loads MAIN from the
 * player's disc into the PS1's RAM (loader.c) and calls the game's main
 * (reset.c) on the game's main thread (threads.c), on PSY-Z's counted clock:
 * each VSync of the game is one frame of the console's time, and no time
 * passes between two, save where the game spins until an interrupt comes
 * (port_spin). PSY-Z draws in software, into a VRAM of its own, and opens no
 * window.
 *
 *   fft_port [--stop-at-main | --stop-at FUNCTION] [--frames N] [--tap BUTTONS | --step STEP...]
 *            [--battle-wait | --battle-auto] [--battle-deploy] [--world-formation] [--battle-effect ID]
 *            [--shot FILE] [--shots DIR] [--set-at WHEN:NAME=on|off] [--card1 FILE] [--card2 FILE] [SETTINGS] [BIN]
 *   fft_port --replay DIR [--battle-effect ID] [--shot FILE] [--card1 FILE] [--card2 FILE] [SETTINGS] [BIN]
 *   fft_port --list-settings [SETTINGS]
 *   SETTINGS: [--settings FILE] [--set NAME=on|off]... [--original]
 *
 * BIN is scus-94221.bin in the current directory when not given; the game
 * reads its sectors through PSY-Z's CD, which asks the loader for them. The
 * settings turn the Developer's Cut's changes on and off (settings.h): those of
 * settings.txt beside the program, or of --settings' FILE in its place, then
 * --set's and --original's in the order given. --original turns every change
 * off: the game is the original disc's. --list-settings writes the settings as
 * they stand, in the form of their file, and ends the program with status 0;
 * --set-at changes one while the game runs (run.h). With
 * --stop-at-main the program stops on the game's main thread where it would
 * call the game's main: a run over a disc whose data are not the game's (the
 * loader test's synthetic disc) goes on past it as those data lead, which
 * differs from one machine to another. With --stop-at it stops where the game
 * calls FUNCTION, a function row's name or MODULE.NAME; with --frames once the
 * game has shown N frames; with --tap it taps BUTTONS on the first pad; with
 * each --step it takes a step of a route, with --battle-wait the pad chooses
 * Wait on each turn of a player's unit, with --battle-auto Auto-battle and
 * Save fading life, with --battle-deploy it fills the deployment's squad and
 * begins the battle, with --world-formation it opens WORLD's menu on the world
 * map and chooses Formation, and with --battle-effect the battle's first
 * effect request plays ability ID's, as the smoke does; with --shot it
 * writes the picture the TV shows where it ends and with --shots each step's
 * in DIR, as PNG (run.h). --card1 and --card2 put the image of a memory card
 * (.mcd, 128 KiB, made formatted when FILE does not exist) in the first and
 * the second port; without one, the port's card is a directory, bu00 or
 * bu10. With --replay the game follows the emulator's trace in DIR on PSY-Z's
 * replay clock (replay.h), with --battle-effect as the emulator's session
 * played it, and the program ends with status 0 at its end and 6 where the
 * game parts from it.
 * The program ends with status 2 when it cannot start (the memory, the disc,
 * the renderer or an option), 3 on a fault memory.c does not do again or a thread
 * threads.c cannot run, 4 when the game reaches a trap, a function the port
 * has no body for yet or where it stops (port_trap), and 5 at --frames. */
#include <psyz/card.h>
#include <psyz/cd.h>
#include <psyz/clock.h>
#include <psyz/video.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fft/port.h"
#include "loader.h"
#include "memory.h"
#include "program.h"
#include "replay.h"
#include "run.h"
#include "settings.h"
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
        "usage: %s [--stop-at-main | --stop-at FUNCTION] [--frames N] [--tap BUTTONS | --step STEP...]\n"
        "  [--battle-wait | --battle-auto] [--battle-deploy] [--world-formation] [--battle-effect ID]\n"
        "  [--shot FILE] [--shots DIR] [--set-at WHEN:NAME=on|off] [--card1 FILE] [--card2 FILE] [SETTINGS] [BIN]\n"
        "       %s --replay DIR [--battle-effect ID] [--shot FILE] [--card1 FILE] [--card2 FILE] [SETTINGS] [BIN]\n"
        "       %s --list-settings [SETTINGS]\n"
        "SETTINGS: [--settings FILE] [--set NAME=on|off]... [--original]\n",
        program, program, program);
    return 2;
}

int main(int argc, char** argv) {
    const char* stop_at = NULL;
    const char* taps = NULL;
    const char* steps[16];
    const char* battle_effect = NULL;
    const char* cards[2] = { NULL, NULL };
    const char* bin = "scus-94221.bin";
    const char* replay = NULL;
    int step_count = 0, battle_wait = 0, battle_auto = 0, battle_deploy = 0, world_formation = 0, i;
    /* The settings of the command line, in its order, and those the run changes. */
    const char** settings = calloc((size_t)argc + 1, sizeof *settings);
    const char** settings_at = calloc((size_t)argc + 1, sizeof *settings_at);
    const char* settings_file = NULL;
    int setting_count = 0, setting_at_count = 0, list_settings = 0;
    unsigned long frames = 0;
    int arg, have_bin = 0;
    if (!settings || !settings_at) {
        fprintf(stderr, "port: out of memory\n");
        return 2;
    }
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
        } else if (strcmp(argv[arg], "--tap") == 0 && arg + 1 < argc && !step_count) {
            taps = argv[++arg];
        } else if (strcmp(argv[arg], "--step") == 0 && arg + 1 < argc && !taps
            && step_count < (int)(sizeof steps / sizeof steps[0])) {
            steps[step_count++] = argv[++arg];
        } else if (strcmp(argv[arg], "--battle-wait") == 0) {
            battle_wait = 1;
        } else if (strcmp(argv[arg], "--battle-auto") == 0) {
            battle_auto = 1;
        } else if (strcmp(argv[arg], "--battle-deploy") == 0) {
            battle_deploy = 1;
        } else if (strcmp(argv[arg], "--world-formation") == 0) {
            world_formation = 1;
        } else if (strcmp(argv[arg], "--battle-effect") == 0 && arg + 1 < argc) {
            battle_effect = argv[++arg];
        } else if (strcmp(argv[arg], "--replay") == 0 && arg + 1 < argc) {
            replay = argv[++arg];
        } else if (strcmp(argv[arg], "--shot") == 0 && arg + 1 < argc) {
            port_run_set_shot(argv[++arg]);
        } else if (strcmp(argv[arg], "--shots") == 0 && arg + 1 < argc) {
            port_run_set_shots(argv[++arg]);
        } else if ((strcmp(argv[arg], "--card1") == 0 || strcmp(argv[arg], "--card2") == 0) && arg + 1 < argc) {
            cards[argv[arg][6] - '1'] = argv[arg + 1];
            arg++;
        } else if (strcmp(argv[arg], "--original") == 0) {
            settings[setting_count++] = "all=off";
        } else if (strcmp(argv[arg], "--set") == 0 && arg + 1 < argc) {
            settings[setting_count++] = argv[++arg];
        } else if (strcmp(argv[arg], "--set-at") == 0 && arg + 1 < argc) {
            settings_at[setting_at_count++] = argv[++arg];
        } else if (strcmp(argv[arg], "--settings") == 0 && arg + 1 < argc) {
            settings_file = argv[++arg];
        } else if (strcmp(argv[arg], "--list-settings") == 0) {
            list_settings = 1;
        } else if (argv[arg][0] != '-' && !have_bin) {
            bin = argv[arg];
            have_bin = 1;
        } else {
            return usage(argv[0]);
        }
    }
    if (replay
        && (stop_at || stop_at_main || taps || step_count || battle_wait || battle_auto || battle_deploy
            || world_formation || frames || setting_at_count)) {
        return usage(argv[0]);
    }
    if (port_settings_read(settings_file) != 0) {
        return 2;
    }
    for (i = 0; i < setting_count; i++) {
        if (port_settings_set(settings[i]) != 0) {
            return 2;
        }
    }
    if (list_settings) {
        port_settings_list();
        return 0;
    }
    port_settings_report();
    if (!port_memory_init()) {
        return 2;
    }
    port_memory_add_game_code(port_game_code_start, port_game_code_end);
    if (port_loader_start(bin, stderr) != 0) {
        return 2;
    }
    /* The trace comes from the emulator's OpenBIOS, which leaves 0 there. */
    if (!replay) {
        port_loader_set_bios_words();
    }
    if ((stop_at && port_run_stop_at(stop_at) != 0) || (taps && port_run_tap(taps) != 0)
        || (battle_effect && port_run_set_battle_effect(battle_effect) != 0)) {
        return 2;
    }
    for (i = 0; i < step_count; i++) {
        if (port_run_add_step(steps[i]) != 0) {
            return 2;
        }
    }
    for (i = 0; i < setting_at_count; i++) {
        if (port_run_add_setting(settings_at[i]) != 0) {
            return 2;
        }
    }
    if ((battle_wait && port_run_set_battle_wait() != 0) || (battle_auto && port_run_set_battle_auto() != 0)) {
        return 2;
    }
    if (battle_deploy) {
        port_run_set_battle_deploy();
    }
    if (world_formation) {
        port_run_set_world_formation();
    }
    for (i = 0; i < 2; i++) {
        if (cards[i] && Psyz_CardSetImage(i, cards[i]) != 0) {
            fprintf(stderr, "port: --card%d: %s is not the image of a memory card (.mcd, 128 KiB)\n", i + 1, cards[i]);
            return 2;
        }
    }
    port_run_set_frames((unsigned int)frames);
    if (Psyz_VideoSetHeadless() != 0) {
        fprintf(stderr, "port: PSY-Z's renderer cannot draw in software\n");
        return 2;
    }
    if (replay) {
        Psyz_ClockSetReplay();
    } else {
        Psyz_ClockSetCounted();
    }
    Psyz_CdSetReadCB(read_disc);
    if (port_run_start() != 0 || (replay && port_replay_start(replay) != 0)) {
        return 2;
    }
    port_thread_run_main(run_game);
    fprintf(stderr, "port: the game's main returned, which on the PS1 reaches a break\n");
    return 1;
}

/* On the replay clock the trace's next interrupts come, on the counted clock
 * the console's time runs to the next. */
void port_spin(void) {
    if (Psyz_ClockIsReplay()) {
        port_replay_spin();
    } else {
        Psyz_ClockSpin();
    }
}

void port_trap(const char* call) {
    fprintf(stderr, "port: %s\n", call);
    port_run_shot();
    exit(4);
}
