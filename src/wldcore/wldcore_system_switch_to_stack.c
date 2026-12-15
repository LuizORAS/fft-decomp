#include "fft/wldcore.h"

/* The C twin of wldcore_system_switch_to_stack.s, which the port compiles: nothing. The calls up to
 * wldcore_system_restore_previous_stack, on the 1 KB of the scratchpad on the PS1, stay on the port's stack. */
void wldcore_system_switch_to_stack(void* stack) {
}
