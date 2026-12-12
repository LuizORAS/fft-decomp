#include "fft/main.h"

/* The C twin of main_system_store_stack_pointer.s, which the port compiles: nothing. The platform keeps the stack a
 * reset goes back to (main_restore_game_loop_stack_pointer). */
void main_system_store_stack_pointer(u32* destination) {
}
