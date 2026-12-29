#include "psx/gte.h"
#include "psx/libgte.h"

/* Same as RotTransPers for four points (RTPT for the first three, then RTPS), with the error flags of both
 * passes combined; returns the fourth point's depth / 4. GsSortSprite projects a rotated sprite's corners this
 * way. */
s32 RotTransPers4(
    SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, SVECTOR* v3, s32* xy0, s32* xy1, s32* xy2, s32* xy3, s32* p, s32* flag) {
/* The port runs the same GTE commands on PSY-Z's GTE, and reads `v3` after the first three points are stored, as
 * the PS1's code does. */
#ifdef PORT
    u32 first_flag;

    gte_ldv3(v0, v1, v2);
    gte_rtpt();
    *xy0 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY0);
    *xy1 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY1);
    *xy2 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2);
    first_flag = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG);
    gte_ldv0(v3);
    gte_rtps();
    *xy3 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2);
    *p = Psyz_GteDataRead(PSYQ_GTE_DATA_IR0);
    *flag = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG) | first_flag;
    return (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_SZ3) >> 2;
#else
    register s32 first_flag __asm__("$3"); /* Retail carries the RTPT flag in v1 across RTPS. */
    s32 depth;
    PSYQ_GTE_ROTPERSP4_FIRST(v0, v1, v2, xy0, xy1, xy2, first_flag);
    PSYQ_GTE_ROTPERSP4_LAST(v3, xy3, p, flag, first_flag, depth);
    return depth >> 2;
#endif
}
