/* LIBGPU 80022f2c-80022fd0. */
#include "psx/libgpu.h"

/* Load the built-in debug font to VRAM: its 16-color CLUT at (`x`, `y` + 128) and its 4-bit texture page at
 * (`x`, `y`), then close every font window. main_gfx_load_efc_fnt and main_gfx_reset_display load it (the
 * first patching this routine's CLUT row, QUIRKS.md). */
void FntLoad(int x, int y) {
/* The port takes the CLUT's row from the immediate main_gfx_load_efc_fnt writes into this function's code on the
 * PS1, which the loader puts in the RAM with the rest of MAIN (QUIRKS.md). */
#ifdef PORT
    g_psyq_gpu_font_clut
        = LoadClut2((u32*)g_psyq_gpu_font_asset.palette, x, y + *(s16*)&g_psyq_gpu_font_clut_y_offset_immediate);
#else
    g_psyq_gpu_font_clut = LoadClut2((u32*)g_psyq_gpu_font_asset.palette, x, y + 128);
#endif
    g_psyq_gpu_font_tpage = LoadTPage(g_psyq_gpu_font_asset.pixels[0], 0, 0, x, y, 128, 32);
    g_psyq_gpu_font_window_count = 0;
    memset(Font, 0, sizeof(Font));
}
