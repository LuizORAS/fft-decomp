#include "psx/gte.h"
#include "psx/libgte.h"

/* Return the GTE's projection distance. GsSortSprite reads it. */
s32 ReadGeomScreen(void) {
/* The port reads PSY-Z's GTE. */
#ifdef PORT
    return Psyz_GteCtrlRead(PSYQ_GTE_CTRL_H);
#else
    s32 screen;
    PSYQ_GTE_CFC2(PSYQ_GTE_CTRL_H, screen);
    return screen;
#endif
}
