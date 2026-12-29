#include "fft/main.h"

/* Roll the five 24-bit raw stats (3 bytes each, little-endian) for a unit type (generic male, generic
 * female, Ramza or monster): each is base << 14 plus a random part below variance << 14, from that
 * type's row of g_main_unit_generation_base_data and g_main_unit_generation_raw_stat_variance. */
void main_unit_generate_base_raw_stats(
    unit_raw_stat_bytes_t raw_stats[UNIT_RAW_STAT_COUNT], main_unit_generation_type_e unit_type) {
    s32 index;

    for (index = 0; index < UNIT_RAW_STAT_COUNT; index++) {
        s32 value = (g_main_unit_generation_base_data + unit_type)->raw_stat_seeds[index] << 14;

        value += (rand() * g_main_unit_generation_raw_stat_variance[unit_type][index]) / 2;
        raw_stats[index].low = value;
        raw_stats[index].middle = (u32)value >> 8;
        raw_stats[index].high = value >> 16;
    }
}
