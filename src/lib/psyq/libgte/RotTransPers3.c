#include "psx/gte.h"
#include "psx/libgte.h"

/* Same as RotTransPers for three points at once (RTPT); returns the last point's depth / 4. The billboard and
 * item-drop sprites use it. */
s32 RotTransPers3(SVECTOR* v0, SVECTOR* v1, SVECTOR* v2, s32* xy0, s32* xy1, s32* xy2, s32* p, s32* flag) {
/* The port runs the same GTE command on PSY-Z's GTE, and stores what it gives in the same order. */
#ifdef PORT
    gte_ldv3(v0, v1, v2);
    gte_rtpt();
    *xy0 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY0);
    *xy1 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY1);
    *xy2 = Psyz_GteDataRead(PSYQ_GTE_DATA_SXY2);
    *p = Psyz_GteDataRead(PSYQ_GTE_DATA_IR0);
    *flag = Psyz_GteCtrlRead(PSYQ_GTE_CTRL_FLAG);
    return (s32)Psyz_GteDataRead(PSYQ_GTE_DATA_SZ3) >> 2;
#else
    s32 depth;
    PSYQ_GTE_ROTPERSP3(v0, v1, v2, xy0, xy1, xy2, p, flag, depth);
    return depth >> 2;
#endif
}
