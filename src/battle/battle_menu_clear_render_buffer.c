#include "fft/battle.h"

/* The C twin of battle_menu_clear_render_buffer.s, which the port compiles: zero `bytes` bytes of buffer. At an odd
 * address, where the original stores unaligned words (QUIRKS.md), it zeroes them too. */
void battle_menu_clear_render_buffer(void* buffer, u32 bytes) {
    memset(buffer, 0, bytes);
}
