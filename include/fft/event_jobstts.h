#ifndef EVENT_JOBSTTS_H
#define EVENT_JOBSTTS_H

/* EVENT/JOBSTTS.OUT: menu screen overlay that runs with BATTLE. */

#include "fft/battle.h"

/* script */
/* JOBSTTS's handlers of the menu display scripts (menu_script_opcode_e), named after the opcode like
 * WORLD's: jobstts_menu_run_display_script runs a script through g_jobstts_menu_script_handlers. */

/* Render-command stream callbacks: every handler consumes and returns a
 * command pointer; every condition is indexed by a row or literal operand. */
typedef menu_instruction_t* (*jobstts_menu_script_handler_t)(menu_instruction_t* instruction);

typedef s32 (*jobstts_menu_script_condition_t)(s32);

/* The opcode that ends a JOBSTTS menu display stream. */
enum {
    JOBSTTS_MENU_SCRIPT_END = 0x16,
};

extern world_menu_window_command_t g_jobstts_menu_window_interior_command;
menu_instruction_t* jobstts_menu_script_reregister_temporary_draw_area(menu_instruction_t* instruction);
extern jobstts_menu_script_condition_t g_jobstts_menu_script_conditions[];
extern jobstts_menu_script_handler_t g_jobstts_menu_script_handlers[22];
extern s32 g_jobstts_menu_display_script_input;
menu_instruction_t* jobstts_menu_script_draw_tiled_rectangle(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_draw_opening_window_frame(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_draw_formatted_number(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_draw_scrollable_list(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_draw_textured_quad(menu_instruction_t* instruction);
void jobstts_menu_run_display_script(menu_instruction_t* instruction, s32 flags);
void jobstts_menu_run_display_script_with_mode(menu_instruction_t* script, s32 flags, s32 event_mode);
menu_instruction_t* jobstts_menu_script_set_draw_area(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_set_draw_priority(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_set_semi_trans(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_draw_window_frame(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_clear_temporary_draw_area(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_if_else_group(menu_instruction_t* instruction);
menu_instruction_t* jobstts_menu_script_if_group(menu_instruction_t* instruction);

/* bits */
/* The two bit readers (most significant bit first); the primary one reads glyph pixels, the unit's
 * unlocked jobs and its learned abilities. */

extern u8 g_jobstts_bits_primary_reset;
extern const u8* g_jobstts_bits_primary_source;
extern s32 g_jobstts_bits_reader_1_index;
void jobstts_bits_init_primary_reader(const u8* data);
u32 jobstts_bits_read_primary(s32 count);

/* input */
/* The pad: newly pressed buttons, the two repeat rates and the page scroll, cleared while the windows
 * open and while the text thread runs. */

typedef enum jobstts_menu_page_scroll_direction {
    JOBSTTS_PAGE_SCROLL_UP = -1,
    JOBSTTS_PAGE_SCROLL_NONE = 0,
    JOBSTTS_PAGE_SCROLL_DOWN = 1,
} jobstts_menu_page_scroll_direction_e;

extern u16 g_jobstts_input_page_scroll_hold_frames;
extern u8 g_jobstts_input_lock_timer;
jobstts_menu_page_scroll_direction_e jobstts_input_read_page_scroll_direction(void);
void jobstts_input_update_with_message_state(void);

/* unit */
/* The unit whose jobs are shown: its job data, copied from BATTLE's unit into the overlay's one record. */

/* Job and ability data copied into JOBSTTS.OUT for the selected unit. */
typedef struct jobstts_unit_job_data {
    s16 job_id;                /* 0x00 */
    s16 entd_slot;             /* 0x02 */
    u16 primary_skillset;      /* 0x04 */
    u8 unit_flags;             /* 0x06 */
    u8 character_identity;     /* 0x07 */
    unit_career_data_t career; /* 0x08; unlocks, learned abilities, levels and JP */
} jobstts_unit_job_data_t;
typedef char jobstts_unit_job_data_size_must_be_158[(sizeof(jobstts_unit_job_data_t) == 158) ? 1 : -1];

extern jobstts_unit_job_data_t* g_jobstts_unit_data[];
extern jobstts_unit_job_data_t g_jobstts_unit_job_data;
void jobstts_unit_copy_job_data(battle_stats_t* unit, jobstts_unit_job_data_t* destination);
void jobstts_unit_init_job_data(s32 unit_id);

/* ability */
/* The chosen job's ability list: the abilities it lists under each category tab, its row conditions
 * and values (learned, CT, MP and JP cost) and its menu. */

extern menu_instruction_t g_jobstts_ability_list_render_commands;
extern u8 g_jobstts_ability_list_initialized;
extern s16 g_jobstts_ability_list_job_name_ids[];

s32 jobstts_ability_build_list(
    s16 unit_index, s16 job_id, menu_ability_category_e ability_category, s16* list, s32 unlearned_only);

s32 jobstts_ability_run_list_menu(void);

/* job */
/* The job list of JOBSTTS's screen, as BUNIT's (bunit_job_*) for the one unit the screen shows. */

extern u32 g_jobstts_job_current_jp;
extern s32 g_jobstts_job_current_mastered;
extern u32 g_jobstts_job_current_total_jp;
extern s32 g_jobstts_job_list_menu_initialized;
extern menu_instruction_t g_jobstts_job_list_render_commands;
extern u16 g_jobstts_job_selected_id;
s32 jobstts_job_build_unit_job_list(u8 unit_id, s16* job_ids, s32 unused);
s32 jobstts_job_calculate_current_jp(s32 index);
s32 jobstts_job_calculate_current_level(s32 index);
s32 jobstts_job_calculate_current_mastered(s32 index);
s32 jobstts_job_calculate_current_total_jp(s32 index);
s32 jobstts_job_get_base(s16 unit_id);
s32 jobstts_job_get_current_jp(s32 unused_row);
s32 jobstts_job_get_current_total_jp(s32 unused_row);
s32 jobstts_job_is_current_mastered(s32 unused_row);

/* gfx */
/* Drawing: the two graphics contexts and their primitive pools, quads, draw areas, VRAM transfers and
 * the window-opening step. */

/* Per-buffer primitive-pool pointers used by JOBSTTS.OUT's renderer: the pools of bunit_menu_gfx_context_t under the
 * same names, in its own type because the two contexts are 244 bytes apart and nothing reads or writes past the pools
 * (no draw-mode pool, no environments). */
typedef struct jobstts_gfx_context {
    u32* otag;                /* 0x00 */
    POLY_F3* poly_f3;         /* 0x04 */
    POLY_FT3* poly_ft3;       /* 0x08 */
    POLY_F4* poly_f4;         /* 0x0c */
    POLY_FT4* textured_quads; /* 0x10 */
    POLY_G3* poly_g3;         /* 0x14 */
    POLY_GT3* poly_gt3;       /* 0x18 */
    POLY_G4* poly_g4;         /* 0x1c */
    POLY_GT4* poly_gt4;       /* 0x20 */
    LINE_F2* lines;           /* 0x24 */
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
    SPRT_8* sprites_8;   /* 0x50; 0x10 stride */
    SPRT_16* sprites_16; /* 0x54 */
    DR_MOVE* moves;      /* 0x58 */
    DR_AREA* draw_areas; /* 0x5c */
    u8 _unused_60[0x94]; /* 0x60 */
} jobstts_gfx_context_t;
typedef char jobstts_gfx_context_size_must_be_244[(sizeof(jobstts_gfx_context_t) == 244) ? 1 : -1];

extern u16 g_jobstts_gfx_background_texture_page;
extern jobstts_gfx_context_t* g_jobstts_gfx_context;
extern jobstts_gfx_context_t* g_jobstts_gfx_context_base;
extern RECT g_jobstts_gfx_draw_area;
extern u16 g_jobstts_gfx_draw_area_count;
extern u16 g_jobstts_gfx_draw_move_count;
extern u16 g_jobstts_gfx_drawenv_y;
extern s8 g_jobstts_gfx_otag_index_locked;
extern u16 g_jobstts_gfx_otag_length;
extern u16 g_jobstts_gfx_poly_ft4_count;
extern s16 g_jobstts_gfx_semitransparency;
extern s8 g_jobstts_gfx_transition_frame;
extern s16 g_jobstts_gfx_transition_height_percent[];
extern POLY_FT4 g_jobstts_gfx_poly_ft4_buffer[];
extern DR_MOVE g_jobstts_gfx_draw_move_buffer[];
extern DR_AREA g_jobstts_gfx_draw_area_buffer[];
extern u32 g_jobstts_gfx_otag_buffer[];
extern jobstts_gfx_context_t g_jobstts_gfx_contexts[];
extern u16 g_jobstts_gfx_poly_f3_capacity;
extern u16 g_jobstts_gfx_poly_g3_capacity;
extern u16 g_jobstts_gfx_poly_f4_capacity;
extern u16 g_jobstts_gfx_poly_g4_capacity;
extern s16 g_jobstts_gfx_poly_f3_count;
extern s16 g_jobstts_gfx_poly_g3_count;
extern s16 g_jobstts_gfx_poly_f4_count;
extern s16 g_jobstts_gfx_poly_g4_count;
extern u16 g_jobstts_gfx_sprite_capacity;
extern u16 g_jobstts_gfx_line_f2_capacity;
extern volatile u16 g_jobstts_gfx_line_g2_capacity; /* LINE_G2 capacity; load order matters in 0x801e49f0 */
extern u16 g_jobstts_gfx_line_f3_capacity;
extern volatile u16 g_jobstts_gfx_line_g3_capacity; /* LINE_G3 capacity; load order matters in 0x801e49f0 */
extern u16 g_jobstts_gfx_line_f4_capacity;
extern u16 g_jobstts_gfx_line_g4_capacity;
extern u16 g_jobstts_gfx_poly_ft3_capacity;
extern s16 g_jobstts_gfx_line_f2_count;
extern u16 g_jobstts_gfx_poly_gt3_capacity;
extern u16 g_jobstts_gfx_poly_ft4_capacity;
extern s16 g_jobstts_gfx_line_g2_count;
extern s16 g_jobstts_gfx_line_f3_count;
extern u16 g_jobstts_gfx_poly_gt4_capacity;
extern s16 g_jobstts_gfx_line_g3_count;
extern s16 g_jobstts_gfx_line_f4_count;
extern s16 g_jobstts_gfx_line_g4_count;
extern s16 g_jobstts_gfx_poly_ft3_count;
extern s16 g_jobstts_gfx_poly_gt3_count;
extern s16 g_jobstts_gfx_poly_gt4_count;
extern u16 g_jobstts_gfx_sprite_8_capacity;
extern u16 g_jobstts_gfx_sprite_16_capacity;
extern u16 g_jobstts_gfx_draw_area_capacity;
extern u16 g_jobstts_gfx_tile_capacity;
extern u16 g_jobstts_gfx_draw_move_capacity;
extern s16 g_jobstts_gfx_tile_count;
extern s16 g_jobstts_gfx_sprite_count;
extern u16 g_jobstts_gfx_tile_1_capacity;
extern u16 g_jobstts_gfx_tile_8_capacity;
extern s16 g_jobstts_gfx_tile_1_count;
extern s16 g_jobstts_gfx_tile_8_count;
extern s16 g_jobstts_gfx_sprite_8_count;
extern u16 g_jobstts_gfx_tile_16_capacity;
extern s16 g_jobstts_gfx_tile_16_count;
extern s16 g_jobstts_gfx_sprite_16_count;
void jobstts_gfx_enqueue_draw_area(RECT* rect, s32 idx);

void jobstts_gfx_enqueue_textured_quad(
    const RECT* rect, s32 u, s32 v, const rgb24_t* color, s32 semitrans, u16 tpage, u16 clut, s32 ot_index);

void jobstts_gfx_enqueue_textured_quad_corners(
    world_textured_quad_source_t* quad, rgb24_t* color, s32 semitrans, s32 ot_index);

void jobstts_gfx_enqueue_textured_quad_list(
    battle_menu_sprite_cell_t* sprites, rgb24_t* color, s32 semitrans, u16 tpage, u16 clut, s32 ot_index, s32 count);

void jobstts_gfx_enqueue_textured_quad_rect(
    RECT* rect, battle_menu_icon_source_t* tex, rgb24_t* color, s32 semitrans, s32 ot_index);

s32 jobstts_gfx_get_transition_frame(void);

void jobstts_gfx_init_contexts(jobstts_gfx_context_t* base, u32* otag, POLY_F3* poly_f3, POLY_FT3* poly_ft3,
    POLY_F4* poly_f4, POLY_FT4* textured_quads, POLY_G3* poly_g3, POLY_GT3* poly_gt3, POLY_G4* poly_g4,
    POLY_GT4* poly_gt4, LINE_F2* line_f2, LINE_F3* line_f3, LINE_F4* line_f4, LINE_G2* line_g2, LINE_G3* line_g3,
    LINE_G4* line_g4, TILE* tiles, TILE_1* tiles_1, TILE_8* tiles_8, TILE_16* tiles_16, SPRT* sprites,
    SPRT_8* sprites_8, SPRT_16* sprites_16, DR_MOVE* draw_moves, DR_AREA* draw_areas);

void jobstts_gfx_init_primitive_buffers(jobstts_gfx_context_t* context);
void jobstts_gfx_set_transition_frame(s32 frame);
void jobstts_gfx_swap_context_and_clear_otag(s32 first_otag, s32 unused);
void jobstts_gfx_enqueue_draw_move(const RECT* rect, s32 u, s32 v, s32 otag_index);

void jobstts_gfx_enqueue_oriented_textured_quad(
    RECT* rect, texture_source_t* uv, rgb24_t* color, s32 orientation, s32 semitrans, s32 ot_index);

/* text */
/* Text: glyphs rendered into 4bpp images, text-id rows uploaded to VRAM, the palette CLUTs, the help
 * thread and the help text table. */

extern u8 g_jobstts_text_thread_running_state;

/* The "%d" literal that JOBSTTS.OUT keeps at overlay file offset 0, i.e. the
 * three data bytes ahead of the first function. */
extern const char g_jobstts_text_decimal_format[];

extern s32 g_jobstts_text_selected_job_id;

void jobstts_text_render_encoded_ids_to_image(u8* image, battle_menu_text_image_bounds_t* rect, s32 unused,
    s32 max_chars, u8* font, s16* ids, s32 count, s16 glyph, s32 unused_flags);

void jobstts_text_render_id_rows_to_vram(u8* text_table, s16* list, RECT* rect, s32 style);
const u8* jobstts_text_find_entry_by_index(const u8* text, s16 terminators, s32 unused_2);
void jobstts_text_start_help_thread(s32 thread_data);
extern u32 g_jobstts_help_text_table[];

/* menu */
/* The job list and the ability list as scrollable lists with saved positions, the selectors, the cursor
 * and the palette mode. */

extern s16* g_jobstts_menu_list_entries;
extern s16 g_jobstts_menu_list_entry_count;
extern s16 g_jobstts_menu_list_row_height;
extern s32 g_jobstts_menu_list_row_index;
extern s16 g_jobstts_menu_list_row_rendering;
extern s16 g_jobstts_menu_list_scroll_offset_y;
extern s16 g_jobstts_menu_list_selected_index;
extern u8* g_jobstts_menu_list_text_table;
extern s16 g_jobstts_menu_list_visible_rows;
extern u16 g_jobstts_menu_list_vram_width;
extern s16 g_jobstts_menu_scroll_base_index;
extern u16 g_jobstts_menu_selection_values[];
extern u8 g_jobstts_menu_palette_image[];
extern s16 g_jobstts_menu_list_row_group_count;
extern s8 g_jobstts_menu_list_redraw_pending;
extern u8 g_jobstts_menu_list_glyph_width;
extern u8 g_jobstts_menu_list_text_columns;
extern s8 g_jobstts_menu_list_scroll_direction; /* read with lb (jobstts_menu_script_draw_scrollable_list) */
extern u16 g_jobstts_menu_list_cursor_anim_state;
extern s16 g_jobstts_menu_list_scroll_entry_ids;
extern u16 g_jobstts_menu_list_scroll_progress;
extern bunit_menu_selection_record_t g_jobstts_menu_selection_records[5];

/* Window right edge; WORLD's twin stores it to g_world_menu_window_right_x. */
extern s16 g_jobstts_menu_window_right_x;

void jobstts_menu_clear_selection_record(s32 index);
void jobstts_menu_clear_selection_records(void);
void jobstts_menu_clear_selection_values(void);
void jobstts_menu_draw_scrollable_list(const menu_instruction_t* script);
void jobstts_menu_init_scrollable_list(s16* entries, s32 selected_index, s32 scroll_base_index, u8* text_table);
void jobstts_menu_init_scrollable_list_core(s16* entries, s32 selected_index, u8* text_table);
void jobstts_menu_scroll_list_by_page(jobstts_menu_page_scroll_direction_e direction, const menu_instruction_t* list);
s32 jobstts_menu_update_job_list(void);
void jobstts_menu_set_selection_record(s32 index, s32 selected_index, s32 scroll_index, s16* abilities);
s32 jobstts_menu_update_wrapped_horizontal_selection(u16 count, u8 index, s32 buttons);
void jobstts_menu_load_images_and_clear_selection(void);
void jobstts_menu_get_selection_record(s32 index, s16* out_selected_index, s16* out_scroll_index, const s16* abilities);

void jobstts_menu_init_and_draw_scrollable_list(
    s16* entries, s32 selected_index, s32 scroll_base_index, u8* text_table, const menu_instruction_t* script);

void jobstts_menu_init_and_draw_scrollable_list_simple(
    s16* entries, s32 selected_index, u8* text_table, const menu_instruction_t* script);

/* screen */
/* The entry point, which BATTLE's event frame calls once a frame while the companion overlay state is
 * JOBSTTS, the page it runs and the queued sound. */

enum {
    JOBSTTS_LIST_COMMAND_VISIBLE_ROWS_INDEX = 6,
};

extern u8 g_jobstts_sound_queued_effect_id; /* main_sfx_e */
extern s8 g_jobstts_active_page;            /* menu_job_list_step_e; each page's function returns the next one */
extern u8 g_jobstts_initialized;
extern u8 g_jobstts_previous_event_mode;
u32* jobstts_entrypoint(s32 unit, void* unused_otag);

#endif
