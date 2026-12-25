#include "fft/menu.h"
#include "fft/script.h"
#include "psx/types.h"

/* FlipMessagePortrait (EVENT_OPCODE_FLIP_MESSAGE_PORTRAIT, unused by the scenario scripts): toggle
 * bit 0 of portrait_flipped of the menu window buffer whose message_id matches the operand. BATTLE
 * and WORLD compile this text.
 *
 * record_index is never assigned: the target indexes with whatever $s0 holds on entry and tests that
 * one record six times; when it matches, the six toggles cancel and bit 0 ends as it was. */
void script_toggle_message_portrait_flip(const u8* parameters) {
    s32 record_index;
    s32 i;
    s16 message_id;

#ifdef PORT
    /* The port tests the first record, where the six toggles cancel too (QUIRKS.md). */
    record_index = 0;
#endif
    message_id = script_load_halfword(parameters);
    for (i = 0; i < 6; i++) {
        if (g_menu_window_buffers[record_index].message_id == message_id) {
            g_menu_window_buffers[record_index].portrait_flipped++;
            g_menu_window_buffers[record_index].portrait_flipped &= 1;
        }
    }
}
