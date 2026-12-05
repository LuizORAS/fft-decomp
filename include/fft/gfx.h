#ifndef GFX_H
#define GFX_H

/* Graphics records shared across modules: points, rectangles, textures and sprites. */

#include "psx/libgpu.h"
#include "psx/types.h"

/* geometry */
/* Neutral 2D/3D point, rectangle and color records for shapes the Psy-Q SDK
 * does not define.
 *
 * Use the SDK type whenever its layout and signedness fit exactly: DVECTOR
 * for GTE screen coordinates (SXY), SVECTOR/VECTOR for padded GTE vectors,
 * RECT for signed x/y/w/h rectangles and CVECTOR for r/g/b plus a code or
 * padding byte. These types cover the remaining cases. Field signedness is
 * part of the choice, not a detail: s16 fields load with lh and u16 fields
 * with lhu, so pick the variant whose loads match the target.
 *
 * Battle real positions are VECTORs (vx = x, vy = height, vz = map depth) and
 * screen positions and rotations are SVECTORs in the same order; keep those
 * in the SDK types rather than vec3s16_t/vec3u16_t. */

/* Three byte-sized RGB channels, used for colors and per-channel values.
 * CVECTOR adds a fourth byte; these records have a three-byte stride. */
typedef struct rgb24 {
    u8 r;
    u8 g;
    u8 b;
} rgb24_t;
typedef char assert_rgb24_size[sizeof(rgb24_t) == 3 ? 1 : -1];

/* Signed RGB channels for color tracks and per-channel offsets. */
typedef struct rgb_s8 {
    s8 r;
    s8 g;
    s8 b;
} rgb_s8_t;
typedef char rgb_s8_size_must_be_3[sizeof(rgb_s8_t) == 3 ? 1 : -1];

/* Packed PS1 color: the high bit enables semi-transparency for textured pixels. */
typedef struct rgba5551 {
    u16 red : 5;
    u16 green : 5;
    u16 blue : 5;
    u16 semi_transparent : 1;
} rgba5551_t;
typedef char assert_rgba5551_size[sizeof(rgba5551_t) == 2 ? 1 : -1];

enum {
    PALETTE_COLOR_COUNT = 16,
    CLUT_PALETTE_COUNT = 16,
};

/* Sixteen packed texture colors. */
typedef rgba5551_t palette_t[PALETTE_COLOR_COUNT];
typedef char assert_palette_size[sizeof(palette_t) == 32 ? 1 : -1];

/* Sixteen palette banks. */
typedef palette_t clut_t[CLUT_PALETTE_COUNT];
typedef char assert_clut_size[sizeof(clut_t) == 512 ? 1 : -1];

/* Signed 16-bit lower and upper bounds. */
typedef struct ranges16 {
    s16 min;
    s16 max;
} ranges16_t;
typedef char ranges16_size_must_be_4[sizeof(ranges16_t) == 4 ? 1 : -1];

/* Signed 32-bit lower and upper bounds. */
typedef struct ranges32 {
    s32 min;
    s32 max;
} ranges32_t;
typedef char ranges32_size_must_be_8[sizeof(ranges32_t) == 8 ? 1 : -1];

/* Use DVECTOR for GTE screen coordinates, SVECTOR/VECTOR for padded GTE
 * vectors, RECT for signed rectangles and CVECTOR for r/g/b plus a code byte.
 * The point types below cover other field widths and signedness. Battle world
 * positions use VECTOR for 20.12 values and SVECTOR for integer values
 * (vx = x, vy = height, vz = map depth). Rotations also use SVECTOR. */
/* Signed 16-bit x/y pair: screen offsets, sprite positions and per-axis
 * factors that are not GTE output. */
typedef struct point16 {
    s16 x;
    s16 y;
} point16_t;
typedef char assert_point16_size[sizeof(point16_t) == 4 ? 1 : -1];

/* Unsigned 16-bit x/y pair, e.g. VRAM or texture-page positions. */
typedef struct upoint16 {
    u16 x;
    u16 y;
} upoint16_t;
typedef char assert_upoint16_size[sizeof(upoint16_t) == 4 ? 1 : -1];

/* RECT layout with unsigned fields, for rectangles the target reads with lhu. */
typedef struct urect16 {
    u16 x;
    u16 y;
    u16 w;
    u16 h;
} urect16_t;
typedef char assert_urect16_size[sizeof(urect16_t) == 8 ? 1 : -1];

void gfx_enqueue_tile(const RECT* rect, const rgb24_t* color, u8 semi, s32 idx);
void gfx_enqueue_line_f2(const point16_t endpoints[2], const rgb24_t* color, u8 semitrans, s32 otag_index);

/* gfx */
/* Drawing records BATTLE, WORLD and the overlays share: texture flips, image load parameters, the fade
 * tile and its intensity, scaled draw-area pairs, the glyph blit, textured quad and rectangle sources,
 * oriented quads, item icon sources, the formation background state and BATTLE's fade overlay. */

/* Sprite-sheet frame: sampled rectangle and scaled screen offset. */
typedef struct sprite_sheet_frame {
    RECT source;
    point16_t offset;
} sprite_sheet_frame_t;
typedef char assert_sprite_sheet_frame_size[sizeof(sprite_sheet_frame_t) == 12 ? 1 : -1];

/* Eight-bit texture coordinates within a PS1 texture page. */
typedef struct uv8 {
    u8 u;
    u8 v;
} uv8_t;
typedef char assert_uv8_size[sizeof(uv8_t) == 2 ? 1 : -1];

typedef enum texture_uv_flip {
    TEXTURE_UV_FLIP_NONE = 0,
    TEXTURE_UV_FLIP_X = 1,
    TEXTURE_UV_FLIP_Y = 2,
    TEXTURE_UV_FLIP_XY = TEXTURE_UV_FLIP_X | TEXTURE_UV_FLIP_Y,
} texture_uv_flip_e;

/* Unpadded signed 16-bit x/y/z triple (6 bytes; SVECTOR is 8). */
typedef struct vec3s16 {
    s16 x;
    s16 y;
    s16 z;
} vec3s16_t;
typedef char assert_vec3s16_size[sizeof(vec3s16_t) == 6 ? 1 : -1];

/* Texture and screen placement for gfx_init_image_loading (12 bytes).
 * BATTLE's table at 0x80155838 holds one per menu sprite. */
typedef struct image_load_parameters {
    s16 x_load;
    s16 y_load;
    u16 width;
    u16 height;
    u16 x_screen_offset;
    u16 y_screen_offset;
} image_load_parameters_t;

/* Two DR_AREA packets and their corresponding rectangles.
 * Builders choose scaling percentages and rectangle placement. */
typedef struct world_scaled_draw_area_pair {
    DR_AREA areas[2]; /* 0x00 */
    RECT rects[2];    /* 0x18 */
} world_scaled_draw_area_pair_t;
typedef char world_scaled_draw_area_pair_size_must_be_40[sizeof(world_scaled_draw_area_pair_t) == 40 ? 1 : -1];

void gfx_build_scaled_draw_area_pair_swapped(
    world_scaled_draw_area_pair_t* packets, const RECT* geometry, s32 step, s32 flag);

/* The 0x10-byte glyph blit descriptor used by the window frame threads and filled
 * by world_option_text_set_blit_source_rect / _destination_origin. The stride is
 * the surface width in pixels. */
typedef struct world_glyph_blit {
    RECT rect;  /* 0x00 */
    s32 stride; /* 0x08 */
    u32 color;  /* 0x0c: 32-bit color value the decimal renderers set by value sign
                 * (0x77777777, 0xbbbbbbbb, ...) and clear after each draw */
} world_glyph_blit_t;
typedef char world_glyph_blit_size_must_be_16[sizeof(world_glyph_blit_t) == 16 ? 1 : -1];

/* Texture primitive used by the WORLD/BATTLE image-loading and
 * texture-page allocation helpers: a SPRT
 * (code 0x64-0x67) or a POLY_FT4. Both carry the CLUT at 0x0e, which the icon
 * slot helpers overwrite. */
typedef union world_texture_primitive {
    SPRT sprt;
    POLY_FT4 ft4;
} world_texture_primitive_t;

/* Textured menu quad source for world_gfx_enqueue_textured_quad_corners (0x8012ccd0):
 * four screen points, four texture points (only the low byte of each
 * 16-bit value is used), then the CLUT and texture page. */
typedef struct world_textured_quad_source {
    s16 x0, y0; /* 0x00 */
    s16 x1, y1; /* 0x04 */
    s16 x2, y2; /* 0x08 */
    s16 x3, y3; /* 0x0c */
    u16 u0;     /* 0x10 */
    u16 v0;     /* 0x12 */
    u16 u1;     /* 0x14 */
    u16 v1;     /* 0x16 */
    u16 u2;     /* 0x18 */
    u16 v2;     /* 0x1a */
    u16 u3;     /* 0x1c */
    u16 v3;     /* 0x1e */
    u16 clut;   /* 0x20 */
    u16 tpage;  /* 0x22 */
} world_textured_quad_source_t;

void gfx_enqueue_textured_quad_corners(
    const world_textured_quad_source_t* src, const rgb24_t* color, s32 semi, s32 idx);

/* Gouraud-textured rectangle source for world_gfx_enqueue_gouraud_textured_quad
 * (0x8012cfd4) and bunit_gfx_enqueue_gouraud_textured_quad: screen rectangle,
 * texture origin (only the low byte of u/v is used; the texture extent is the
 * screen extent), CLUT and texture page. The caller also passes four RGB
 * triples, one per corner. */
typedef struct world_textured_rect_source {
    s16 x, y;  /* 0x00 */
    s16 w, h;  /* 0x04 */
    s16 u;     /* 0x08 */
    u16 v;     /* 0x0a */
    u16 clut;  /* 0x0c */
    u16 tpage; /* 0x0e */
} world_textured_rect_source_t;
typedef char world_textured_rect_source_size_must_be_16[sizeof(world_textured_rect_source_t) == 16 ? 1 : -1];

void gfx_enqueue_gouraud_textured_quad(
    const world_textured_rect_source_t* rect, const rgb24_t* color, s32 semitrans, s32 otag_index);

/* Full-screen fade primitive pair: a TILE followed by the DR_MODE that
 * selects its texture page and window. */
typedef struct battle_fade_overlay {
    TILE tile;    /* 0x00 */
    DR_MODE mode; /* 0x10 */
} battle_fade_overlay_t;
typedef char battle_fade_overlay_size_must_be_28[(sizeof(battle_fade_overlay_t) == 28) ? 1 : -1];

void gfx_set_draw_mode_for_texture_page(DR_MODE* mode, s32 page);
void gfx_set_draw_mode_from_origin(DR_MODE* mode, const point16_t* origin);
void gfx_submit_screen_fade_overlay(battle_fade_overlay_t* overlay, s32 level);

/* Screen translation used by the sprite geometry helpers. */
typedef struct main_zodiac_draw_offset {
    u8 _unused_00[8];
    upoint16_t position;
} main_zodiac_draw_offset_t;
typedef char main_zodiac_draw_offset_size_must_be_12[sizeof(main_zodiac_draw_offset_t) == 12 ? 1 : -1];

/* Draw state shared by the resident, formation and deployment ZODIAC renderers. */
typedef struct zodiac_draw_context {
    u32* ot;             /* 0x00: ordering table entry the primitives link into */
    s32 brightness;      /* 0x04: low byte is r0/g0/b0 of every sprite; WORLD stores g_world_menu_color_red */
    s32 link_primitives; /* 0x08: nonzero: link each sprite into the OT */
    s16 scale_x;         /* 0x0c: signed scale with 12 fractional bits; ONE = 1.0 */
    s16 scale_y;         /* 0x0e: signed scale with 12 fractional bits; ONE = 1.0 */
    u8 _unused_10[8];
    main_zodiac_draw_offset_t offset; /* 0x18 */
} zodiac_draw_context_t;

/* Twelve-byte texture cell copied by the formation portrait producers and
 * embedded in oriented menu quads. */
typedef struct texture_source {
    s16 u;     /* 0x00 */
    u16 v;     /* 0x02 */
    s16 w;     /* 0x04 */
    s16 h;     /* 0x06 */
    u16 clut;  /* 0x08 */
    s16 tpage; /* 0x0a */
} texture_source_t;
typedef char texture_source_size_must_be_12[sizeof(texture_source_t) == 12 ? 1 : -1];

/* Screen rectangle and texture source, passed to the oriented-quad readers.
 * Equipment-slot marker arrays have a 0x14-byte stride. */
typedef struct world_oriented_quad {
    point16_t position;      /* 0x00 */
    u16 w;                   /* 0x04 */
    u16 h;                   /* 0x06 */
    texture_source_t source; /* 0x08 */
} world_oriented_quad_t;
typedef char world_oriented_quad_size_must_be_20[sizeof(world_oriented_quad_t) == 20 ? 1 : -1];

/* Three signed 32-bit components without VECTOR's trailing 32-bit padding field. */
typedef struct battle_effect_gravity {
    s32 x;
    s32 y;
    s32 z;
} battle_effect_gravity_t;
typedef char assert_vec3s32_size[sizeof(battle_effect_gravity_t) == 12 ? 1 : -1];

extern u32* g_gfx_current_otag_entry;

/* Scene-local GPU texture window; also the default draw-area rectangle. */
extern RECT g_menu_disabled_texture_window;

/* camera */
/* The camera fusion tracks that BATTLE's and WORLD's camera threads step through (keys and tracks), with
 * the pitch threshold and the fusion hold sentinel. */

/* One of the 137 fixed-size blocks in EVTCHR.BIN. No native pointer tables
 * or widened 32-bit unit-animation headers are present in the file. */
typedef struct evtchr_file_record {
    u8 sequence_offsets[0x40][4]; /* 0x0000; signed 32-bit offsets, -1 resolves to zero */
    u8 sequence_data[0x400];      /* 0x0100 */
    u8 frame_offsets[0x28][4];    /* 0x0500; signed 32-bit offsets, -1 resolves to zero */
    u8 frame_data[0x1e0];         /* 0x05a0; copied into both native frame sets */
    u8 cluts[16 * 16 * 2];        /* 0x0780; 16 palettes of 16 little-endian colors */
    u8 pixels[200 * 128];         /* 0x0980; 256x200, 4bpp */
    u8 _unused_6d80[0xa80];       /* unread tail of the 0x7800-byte block */
} evtchr_file_record_t;
typedef char evtchr_file_record_size_must_be_30720[sizeof(evtchr_file_record_t) == 30720 ? 1 : -1];

enum {
    BATTLE_CAMERA_FUSION_HOLD_SENTINEL = 0x2710,
};

/* Provisional camera interpolation key: frame time and target value. */
typedef struct battle_camera_key {
    s32 time;  /* 0x00; cumulative frame of this key */
    s32 value; /* 0x04 */
    u8 _unused_08[8];
} battle_camera_key_t;
typedef char battle_camera_key_size_must_be_16[sizeof(battle_camera_key_t) == 16 ? 1 : -1];

/* Provisional per-component camera fusion track (0xa4 bytes), seeded by the
 * *_camera_fusion_thread and advanced by *_camera_step_track. */
typedef struct battle_camera_track {
    battle_camera_key_t keys[8]; /* 0x00 */
    s32 key_count;               /* 0x80 */
    s32 segment;                 /* 0x84; first key of the active segment */
    s32 frame;                   /* 0x88; frames since the track started */
    s32 segment_frame;           /* 0x8c; frames into the active segment */
    s32 prev_time;               /* 0x90; Q12 */
    s32 prev_value;              /* 0x94; Q12 */
    s32 start_value;             /* 0x98; Q12 */
    s32 segment_duration;        /* 0x9c */
    s32 finished;                /* 0xa0 */
} battle_camera_track_t;
typedef char battle_camera_track_size_must_be_164[sizeof(battle_camera_track_t) == 164 ? 1 : -1];

/* gfx */
/* Unit sprites and what is drawn around them: the SHP frames and SEQ animations of each sheet and the
 * loader that reads them, the nine spritesheet slots and the two EVTCHR slots in VRAM, the sprite primitive
 * ring and the two render buffers, unit palettes and tints and the fade-out removal, the numbers and
 * messages after an action, status bubbles, shadows, the map cursor, the wait arrows and the screen color
 * modulation. */

extern s32 g_gfx_tpage7_free_rect_pixels[4];
extern s32 g_gfx_tpage7_free_rect_cells[4];
void gfx_alloc_tpage7_vram(RECT* rect, void* primitive, u32* image);
void gfx_free_tpage7_vram(RECT* rect);
void gfx_clear_tpage7_vram_allocation_grid(void);

/* Independent 15-row, 16-column grids for BATTLE and WORLD. */
extern u8 g_gfx_tpage7_vram_allocation_grid[15][16];

/* Round x, y, width and height from texture pixels to 16-pixel cells. */
static inline void texture_rect_pixels_to_cells(const s32 pixels[4], s32 cells[4]) {
    s32 i;
    s32 value;

    for (i = 0; i < 4; i++) {
        value = pixels[i] >> 4;
        cells[i] = value;
        if (pixels[i] & 0xf) {
            cells[i] = value + 1;
        }
    }
}

/* primitives */
/* Primitive submission: drawing a GPU primitive at once or appending it to the secondary OT, and
 * per-primitive edits (UV flip, brightness, gradient grids). */

/* Scene-local primitive submission state. */
extern u16 g_gfx_draw_primitives_immediately;

void gfx_append_gpu_primitive_to_secondary_otag(void* primitive);
void gfx_draw_or_append_gpu_primitive(void* primitive);
void gfx_flip_poly_ft4_uv_if_negative(POLY_FT4* primitive, s32 direction);
void gfx_set_primitive_brightness(P_TAG* primitive, s32 brightness);
void gfx_build_gradient_grid_primitives(POLY_GT4* poly);

void gfx_init_image_loading(
    void* primitive, const point16_t* base_load, const RECT* base_screen, const image_load_parameters_t* parameters);

/* WORLD's drawing: the two packet buffers with their primitive pools and counts, quads, tiles, lines,
 * draw modes and areas, VRAM transfers, portraits, the zodiac backdrop, the tpage-7 allocator, the
 * WLDFACE image, the screen fade tile and the EVTCHR load. */

/* Signed 32-bit width/height pair. */
typedef struct wldcore_text_dimensions {
    s32 width;
    s32 height;
} wldcore_text_dimensions_t;
typedef char wldcore_text_dimensions_size_must_be_8[sizeof(wldcore_text_dimensions_t) == 8 ? 1 : -1];

void gfx_move_image_and_wait(RECT* rect, s16 x, s16 y);

/* Drawing: portraits and the party portrait textures, scaled sprites, frame tiles and quads, the
 * gradient grid, shaded strips, draw areas and CLUT rectangles. */

extern RECT g_gfx_portrait_origin;
extern u8 g_gfx_portrait_transition_offsets[];
void gfx_clip_portrait_poly_from_left(POLY_FT4* poly, s32 amount);
void gfx_clip_portrait_poly_from_right(POLY_FT4* poly, s32 amount);
void gfx_set_clut_rect_from_id(RECT* rect, u16 clut_id);
void gfx_set_formation_icon_uv(POLY_FT4* poly, s32 index);

void gfx_set_scaled_poly_ft4_4bpp(POLY_FT4* poly, const point16_t* texture_page, const RECT* position,
    const sprite_sheet_frame_t* sprite_rect, const point16_t* scale, const main_zodiac_draw_offset_t* base);

void menu_build_unit_portrait_transition(const RECT* texture_rect, s32* transition, const s32* first_portrait,
    const s32* second_portrait, palette_t palettes[2], POLY_FT4* poly, s32 direction);

/* Drawing: the packet pools and the two frame buffers, the fades, portraits, quads, tiles, draw
 * areas and VRAM transfers, the distance-shaded rows and the cursor trail. */

/* Menu frame buffer: primitive pools followed by drawing/display state. BUNIT uses the environments; EQUIP owns the
 * same 236-byte buffers without reading or writing the environment suffix. JOBSTTS has its own type with the same pools
 * (jobstts_gfx_context_t): its contexts are 244 bytes apart and nothing past the pools is used. */
typedef struct bunit_menu_gfx_context {
    u32* otag;                /* 0x00 */
    POLY_F3* poly_f3;         /* 0x04 */
    POLY_FT3* poly_ft3;       /* 0x08 */
    POLY_F4* poly_f4;         /* 0x0c */
    POLY_FT4* textured_quads; /* 0x10 */
    POLY_G3* poly_g3;         /* 0x14 */
    POLY_GT3* poly_gt3;       /* 0x18 */
    POLY_G4* poly_g4;         /* 0x1c */
    POLY_GT4* poly_gt4;       /* 0x20 */
    LINE_F2* lines;           /* 0x24; set up with SetLineF2 by world_gfx_init_packet_pools (0x80125e40), consumed by
                                 world_gfx_enqueue_line_f2 */
    LINE_F3* line_f3;         /* 0x28 */
    LINE_F4* line_f4;         /* 0x2c */
    LINE_G2* line_g2;         /* 0x30 */
    LINE_G3* line_g3;         /* 0x34 */
    LINE_G4* line_g4;         /* 0x38 */
    TILE* tiles;              /* 0x3c */
    TILE_1* tiles_1;          /* 0x40 */
    TILE_8* tiles_8;          /* 0x44 */
    TILE_16* tiles_16;        /* 0x48 */
    /* 0x40..0x54: sized tile/sprite pools in GPU code order; BUNIT initializes the same slots with SetTile1/8/16 and
     * SetSprt8/16. */
    SPRT* sprites;       /* 0x4c */
    SPRT_8* sprites_8;   /* 0x50; 0x10-byte packet stride */
    SPRT_16* sprites_16; /* 0x54 */
    DR_MOVE* moves;      /* 0x58 */
    DR_AREA* draw_areas; /* 0x5c */
    DR_MODE* draw_modes; /* 0x60 */
    DRAWENV draw_env;    /* 0x64 */
    DISPENV disp_env;    /* 0xc0 */
    u8 _unused_d4[0x18]; /* 0xd4 */
} bunit_menu_gfx_context_t;
typedef char bunit_menu_gfx_context_disp_env_must_be_0xc0
    [((unsigned long)&((bunit_menu_gfx_context_t*)0)->disp_env == 0xc0) ? 1 : -1];
typedef char bunit_menu_gfx_context_draw_modes_must_be_0x60
    [((unsigned long)&((bunit_menu_gfx_context_t*)0)->draw_modes == 0x60) ? 1 : -1];
typedef char
    bunit_menu_gfx_context_tiles_must_be_0x3c[((unsigned long)&((bunit_menu_gfx_context_t*)0)->tiles == 0x3c) ? 1 : -1];
typedef char bunit_menu_gfx_context_textured_quads_must_be_0x10
    [((unsigned long)&((bunit_menu_gfx_context_t*)0)->textured_quads == 0x10) ? 1 : -1];
typedef char bunit_menu_gfx_context_size_must_be_236[(sizeof(bunit_menu_gfx_context_t) == 236) ? 1 : -1];

void gfx_load_image_and_wait(RECT* rect, void* data);
void gfx_store_image_and_wait(RECT* rect, void* data);

/* Drawing: the two graphics contexts and their primitive pools, quads, tiles, the zodiac backdrop, the
 * fades and VRAM transfers. */

void gfx_set_scaled_poly_ft4_8bpp(POLY_FT4* poly, const point16_t* texture, const RECT* position,
    const sprite_sheet_frame_t* uv_rect, const point16_t* scale, const main_zodiac_draw_offset_t* offset);

/* OPEN's drawing: the double-buffered 256- or 320-pixel screen, the render records (36-byte animated
 * sprites and 56-byte window images, drawn each frame from a pointer list) with their shared primitive pool,
 * and the full-screen fade overlay. */

/* Two signed 32-bit coordinates, without VECTOR's 32-bit z and padding fields. */
typedef struct open_point32 {
    s32 x;
    s32 y;
} open_point32_t;
typedef char assert_point32_size[sizeof(open_point32_t) == 8 ? 1 : -1];

void gfx_calculate_scaled_rectangle(s32 scale_mode, const RECT* source, RECT* rectangle);

#endif
