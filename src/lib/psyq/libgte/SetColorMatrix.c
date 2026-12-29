#include "psx/gte.h"
#include "psx/libgte.h"

/* Load `matrix` as the GTE's light color matrix. The battle map's light and weather code sets it. */
void SetColorMatrix(MATRIX* matrix) {
/* The port loads PSY-Z's GTE with the same words: the five of the matrix's elements, the last with the padding
 * after it. */
#ifdef PORT
    const u32* word = (const u32*)matrix->m;
    int i;

    for (i = 0; i < 5; i++) {
        Psyz_GteCtrlWrite(PSYQ_GTE_CTRL_LR1_LR2 + i, word[i]);
    }
#else
    PSYQ_GTE_LOAD_MATRIX(matrix, PSYQ_GTE_CTRL_LR1_LR2, PSYQ_GTE_CTRL_LR3_LG1, PSYQ_GTE_CTRL_LG2_LG3,
        PSYQ_GTE_CTRL_LB1_LB2, PSYQ_GTE_CTRL_LB3);
#endif
}
