#include "psx/gte.h"
#include "psx/libgte.h"

/* Set the GTE's projection distance, from the eye to the screen, to `screen`. MAIN's and BATTLE's display
 * set-ups and battle_gfx_draw_unit_sprite_layers set it. */
void SetGeomScreen(int screen) {
/* The port writes the same register of PSY-Z's GTE. */
#ifdef PORT
    Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_H, screen);
#else
    PSYQ_GTE_CTC2(PSYQ_GTE_CTRL_H, screen);
#endif
}
