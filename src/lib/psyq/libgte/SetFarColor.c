#include "psx/gte.h"
#include "psx/libgte.h"

/* Set the GTE's far color, the color depth cueing fades towards, to `r`, `g`, `b` (stored times 16).
 * psyq_gs_init_gte sets black. */
void SetFarColor(s32 r, s32 g, s32 b) {
/* The port writes the same registers of PSY-Z's GTE. */
#ifdef PORT
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_RFC, (u32)r << 4);
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_GFC, (u32)g << 4);
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_BFC, (u32)b << 4);
#else
    r <<= 4;
    g <<= 4;
    b <<= 4;
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_RFC, r);
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_GFC, g);
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_BFC, b);
#endif
}
