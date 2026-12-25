#include "psx/gte.h"
#include "psx/libgte.h"

/* Transform and project `input` to the screen (RTPS): the screen position goes to `xy`, the depth-cue
 * factor to `p` and the error flags to `flag`; returns the depth / 4, an ordering-table index.
 * battle_effect_draw_billboard_sprite and battle_effect_draw_item_drop_sprite use it. */
s32 RotTransPers(SVECTOR* input, s32* xy, s32* p, s32* flag) {
/* The port runs the same GTE command on PSY-Z's GTE, and stores what it gives in the same order. */
#ifdef PORT
    gte_ldv0(input);
    gte_rtps();
    *xy = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2);
    *p = Psyz_GteDataRead(PSYQ_GTE_DATA_IR0);
    *flag = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG);
    return (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_SZ3) >> 2;
#else
    s32 depth;
    PSYQ_GTE_ROTPERSP(input, xy, p, flag, depth);
    return depth >> 2;
#endif
}
