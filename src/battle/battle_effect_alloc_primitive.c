#include "fft/battle_effect.h"

/* Allocate one typed primitive from the effect renderer's circular arena.
 *
 * The original renderer wraps before an allocation that would cross the
 * 0x8000-byte arena boundary; callers consume the result immediately. */
void* battle_effect_alloc_primitive(effect_primitive_type_e primitive_type) {
    /* Pin: unpinned, the offset and the size swap $v1 and $a0. */
    register s32 offset __asm__("$3");
    s32 size;
    s32 value;

    offset = g_battle_effect_prim_buffer_offset;
    /* The run-once loop keeps the size load ahead of the buffer-limit constant. */
    do {
        value = primitive_type << 2;
        size = *(s32*)((u8*)g_battle_effect_primitive_sizes + value);
    } while (0);
    value = BATTLE_EFFECT_PRIMITIVE_BUFFER_SIZE - offset;
    if (value < size) {
        g_battle_effect_prim_buffer_offset = size;
        offset = 0;
    } else {
        value = size + offset;
        g_battle_effect_prim_buffer_offset = value;
    }
    return g_battle_effect_prim_buffer + offset;
}
