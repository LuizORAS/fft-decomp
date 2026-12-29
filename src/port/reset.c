/* The reset. On the PS1 main stores its stack pointer before it starts the
 * game loop, and a reset (main_system_reset_game) loads it back and starts
 * the loop again, which drops every frame in between. Here the game's main
 * thread drops its frames below port_run_game the same way, with longjmp, on
 * its own stack when another thread resets. */
#include <setjmp.h>
#include <stddef.h>

#include "fft/port.h"
#include "program.h"
#include "threads.h"

static jmp_buf game_start;

/* On 64-bit Windows longjmp leaves each frame by the tables of the code it
 * runs through, which the game's code lacks, unless setjmp saves no frame. */
#ifdef _WIN64
#    undef setjmp
#    define setjmp(state) _setjmp((state), NULL)
#endif

void port_run_game(void) {
    if (setjmp(game_start) == 0) {
        port_game_main();
    } else {
        main_system_run_game_loop();
    }
}

static void jump_to_start(void) {
    longjmp(game_start, 1);
}

void port_restart_game_loop(void) {
    port_thread_run_on_main(jump_to_start);
}
