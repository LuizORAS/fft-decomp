#include "fft/wldcore.h"

/* The C twin of wldcore_system_restore_previous_stack.s, which the port compiles: nothing
 * (wldcore_system_switch_to_stack). */
void wldcore_system_restore_previous_stack(void) {
}
