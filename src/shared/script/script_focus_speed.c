#include "fft/script.h"
#include "psx/libgte.h"
#include "psx/types.h"

/* FocusSpeed event instruction: derives the camera move duration from the
 * distance between the current and requested position/rotation and the speed.
 *
 * WORLD's copy, world_script_focus_speed, is built with the division checks.
 * rotation_sum is genuinely uninitialised in the target (s6 is never set; QUIRKS.md). */
void script_focus_speed(u8* parameters, s32* position, s32* rotation) {
    s32 position_delta[4]; /* four slots: the target spaces the arrays 0x10 apart */
    s32 rotation_delta[4];
    s32 speed;
    s32 i;
    s32 value;
    s32 position_sum;
    s32 rotation_sum;

#ifdef PORT
    /* The port starts the sum from what $s6 holds in the event dispatchers on the PS1, the next instruction's
     * opcode (QUIRKS.md). */
    rotation_sum = parameters[sizeof(event_focus_speed_parameters_t)];
#endif
    /* A separate typed Camera cursor reorders the original argument saves. */
    speed = script_load_halfword(((event_focus_speed_parameters_t*)parameters)->speed_le);
    parameters += sizeof(event_focus_speed_parameters_t);
    parameters = ((event_camera_instruction_t*)parameters)->parameters.values.position_le[0];
    position_sum = 0;
    for (i = 0; i < 3; i++) {
        value = script_load_halfword(parameters + i * 2);
        if (value == BATTLE_CAMERA_FUSION_HOLD_SENTINEL) {
            position_delta[i] = 0;
        } else {
            position_delta[i] = value - position[i] / 1024;
        }
        value = script_load_halfword(parameters + i * 2 + sizeof(((event_camera_values_t*)0)->position_le));
        if (value == BATTLE_CAMERA_FUSION_HOLD_SENTINEL) {
            rotation_delta[i] = 0;
        } else {
            rotation_delta[i] = value - rotation[i];
        }
        position_sum += position_delta[i] * position_delta[i];
        rotation_sum += rotation_delta[i] * rotation_delta[i];
    }
    if (position_sum * 2 < rotation_sum) {
        position_sum = rotation_sum / 2;
    }
    position_sum = SquareRoot0(position_sum) / speed;
    if (position_sum == 0) {
        position_sum = 1;
    }
    script_store_halfword(((event_camera_parameters_t*)parameters)->duration_le, position_sum);
}
