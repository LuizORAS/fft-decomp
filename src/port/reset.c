/* The reset. On the PS1 main stores its stack pointer before it starts the
 * game loop, and a reset (main_system_reset_game) loads it back and starts
 * the loop again, which drops every frame in between. Here the program's
 * stack below port_run_game is dropped the same way, with longjmp. */
#include <setjmp.h>

#include "fft/port.h"
#include "program.h"

static jmp_buf game_start;

void port_run_game(void) {
    if (setjmp(game_start) == 0) {
        port_game_main();
    } else {
        main_system_run_game_loop();
    }
}

void port_restart_game_loop(void) {
    longjmp(game_start, 1);
}
