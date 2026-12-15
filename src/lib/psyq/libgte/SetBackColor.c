#include "psx/gte.h"
#include "psx/libgte.h"

/* Set the GTE's background (ambient) color to `r`, `g`, `b` (stored times 16). The battle map's light and
 * weather code sets it. */
void SetBackColor(s32 r, s32 g, s32 b) {
/* The port writes the same registers of PSY-Z's GTE. */
#ifdef PORT
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_RBK, (u32)r << 4);
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_GBK, (u32)g << 4);
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_BBK, (u32)b << 4);
#else
    r <<= 4;
    g <<= 4;
    b <<= 4;
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_RBK, r);
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_GBK, g);
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_BBK, b);
#endif
}
