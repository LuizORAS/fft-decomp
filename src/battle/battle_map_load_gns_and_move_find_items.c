#include "fft/battle_map.h"

enum {
    GNS_INITIAL_LOAD_BYTES = 0x1000,
    GNS_BUFFER_CLEAR_BYTES = 0xbb8,
};

/* Start loading a map: make its Move-Find tiles current (battle_map_load_move_find_item_data),
 * clear the 150-row GNS record buffer and request the first 0x1000 bytes of its GNS file.
 * Returns the record buffer, or 0 when the read cannot start; for a map with no GNS sector it is the
 * buffer bzero returns (QUIRKS.md). */
gns_record_view_t* battle_map_load_gns_and_move_find_items(s32 map_id) {
    u32 selected_map;
    gns_record_view_t* gns_records;
    gns_record_view_t* result;
    u32 lba;

    selected_map = map_id & 0xffff;
    battle_map_load_move_find_item_data(&g_battle_map_move_find_item_data[selected_map]);

    gns_records = g_battle_map_gns_records;
    result = bzero(gns_records, GNS_BUFFER_CLEAR_BYTES);

    lba = g_battle_map_gns_lba[selected_map];
    if (lba != 0) {
        if (main_file_request_read_bytes(lba, GNS_INITIAL_LOAD_BYTES, g_battle_map_data_load_buffer) != 0) {
            return 0;
        }
        result = gns_records;
    }
    return result;
}
