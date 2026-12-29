#include "fft/battle.h"

/* The C twin of battle_text_render_glyph_to_4bpp_image.s, which the port compiles: draw a 10x14 glyph of 2-bit pixels
 * into a 4bpp image, only the rows from text variable $27 up to $28. */
void battle_text_render_glyph_to_4bpp_image(
    const u8* glyph_bitmap, u8* image, world_glyph_blit_t* origin, s32 palette_offset) {
    s32 first_row = g_battle_text_substitution_value_27;
    s32 row_limit = g_battle_text_substitution_value_28;
    s32 row_bytes = (u16)origin->stride >> 1;
    s32 pixel = 0;
    s32 row;
    s32 column;

    image += row_bytes * (u16)origin->rect.y;
    for (row = 0; row < 14 && row < row_limit; row++, image += row_bytes) {
        for (column = 0; column < 10; column++, pixel++) {
            s32 x = (u16)origin->rect.x + column;
            s32 value = glyph_bitmap[pixel >> 2] >> (6 - (pixel & 3) * 2) & 3;

            if (value != 0 && row >= first_row) {
                u8* pair = &image[x >> 1];

                value += palette_offset;
                *pair = (x & 1) ? (*pair & 0x0f) | value << 4 : (*pair & 0xf0) | value;
            }
        }
    }
}
