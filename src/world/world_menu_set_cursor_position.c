#include "fft/world.h"
#include "psx/types.h"

/* Save menu cursor position `index` and return it. WORLD compiles this text twice: the second copy,
 * world_menu_init_cursor_position, puts a tab cursor on its first entry as a list opens, and the item
 * and shop lists keep its result as their category. */
s16 world_menu_set_cursor_position(u8 index, s16 value) {
    g_world_menu_cursor_positions[index] = value;
    return value;
}
