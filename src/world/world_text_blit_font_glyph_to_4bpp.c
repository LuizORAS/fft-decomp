#include "fft/world.h"

/* The C twin of world_text_blit_font_glyph_to_4bpp.s, which the port compiles: draw a 10x14 glyph of 2-bit pixels into
 * a 4bpp image, its first rows from g_world_text_glyph_first_row up to g_world_text_glyph_row_limit. A row it skips
 * takes none of the glyph's pixels, unlike battle_text_render_glyph_to_4bpp_image's. */
void world_text_blit_font_glyph_to_4bpp(const u8* glyph, u8* image, world_glyph_blit_t* origin, s32 palette) {
    s32 first_row = g_world_text_glyph_first_row;
    s32 row_limit = g_world_text_glyph_row_limit;
    s32 row_bytes = (u16)origin->stride >> 1;
    s32 pixel = 0;
    s32 row;
    s32 column;

    image += row_bytes * (u16)origin->rect.y;
    for (row = 0; row < 14 && row < row_limit; row++, image += row_bytes) {
        if (row < first_row) {
            continue;
        }
        for (column = 0; column < 10; column++, pixel++) {
            s32 x = (u16)origin->rect.x + column;
            s32 value = glyph[pixel >> 2] >> (6 - (pixel & 3) * 2) & 3;

            if (value != 0) {
                u8* pair = &image[x >> 1];

                value += palette;
                *pair = (x & 1) ? (*pair & 0x0f) | value << 4 : (*pair & 0xf0) | value;
            }
        }
    }
}
