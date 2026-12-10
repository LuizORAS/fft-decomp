#include "fft/main.h"
#include "fft/port.h"

/* The C twin of main_restore_game_loop_stack_pointer.s, which the port compiles: back to the top of
 * main_system_run_game_loop, dropping every frame in between. */
void main_restore_game_loop_stack_pointer(u32* source) {
    port_restart_game_loop();
}
