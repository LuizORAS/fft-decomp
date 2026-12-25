#include "fft/battle.h"

/* The C twin of text_blit_glyph.s, which the port compiles: copy the 4bpp pixels of glyph's rect of source into pixels
 * at position, skipping the transparent ones and adding position's color to the others; nothing at an x of 256 or
 * more. */
void text_blit_glyph(
    const u8* source, u8* pixels, const world_glyph_blit_t* glyph, const world_glyph_blit_t* position) {
    const u32* source_row;
    u32* row;
    u32 source_row_bit;
    u32 row_bit;
    s32 rows;

    if ((u16)position->rect.x >= 256) {
        return;
    }
    source += ((u16)glyph->stride >> 1) * (u16)glyph->rect.y + ((u16)glyph->rect.x >> 1);
    source_row = (const u32*)((u32)source & ~3);
    source_row_bit = ((u32)source & 3) * 8 + (glyph->rect.x & 1) * 4;
    pixels += ((u16)position->stride >> 1) * (u16)position->rect.y + ((u16)position->rect.x >> 1);
    row = (u32*)((u32)pixels & ~3);
    row_bit = ((u32)pixels & 3) * 8 + (position->rect.x & 1) * 4;
    for (rows = (u16)glyph->rect.h; rows != 0; rows--) {
        const u32* from = source_row;
        u32* to = row;
        u32 from_bit = source_row_bit;
        u32 to_bit = row_bit;
        s32 columns = (u16)glyph->rect.w;

        while (columns != 0) {
            u32 pixel;

            /* Retail: a zero word skips eight pixels even from its middle, the next word's first ones with it
             * (QUIRKS.md). */
            if (*from == 0 && columns >= 8) {
                from++;
                to++;
                columns -= 8;
                continue;
            }
            pixel = *from & 0xf << from_bit;
            if (pixel != 0) {
                pixel = (pixel + position->color) >> from_bit & 0xf;
                *to = (*to & ~(0xf << to_bit)) | pixel << to_bit;
            }
            from_bit += 4;
            if (from_bit == 32) {
                from_bit = 0;
                from++;
            }
            to_bit += 4;
            if (to_bit == 32) {
                to_bit = 0;
                to++;
            }
            columns--;
        }
        row_bit += (u16)position->stride << 2;
        row += row_bit >> 5;
        row_bit &= 31;
        source_row_bit += (u16)glyph->stride << 2;
        source_row += source_row_bit >> 5;
        source_row_bit &= 31;
    }
}
