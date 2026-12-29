#include "fft/world.h"
#include "psx/libc.h"

/* The C twin of world_menu_clear_render_buffer.s, which the port compiles: zero `count` bytes of dst. At an odd
 * address, where the original stores unaligned words (QUIRKS.md), it zeroes them too. */
void world_menu_clear_render_buffer(void* dst, u32 count) {
    memset(dst, 0, count);
}
