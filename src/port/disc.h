#ifndef PORT_DISC_H
#define PORT_DISC_H

/* The player's disc: a raw image of 2352-byte sectors (a BIN), and the files
 * its ISO 9660 file system holds. */

#include <stdint.h>

/* A raw sector, and the user data of a Mode 2 Form 1 sector, which starts
 * after its sync, header and subheader. */
#define PORT_DISC_RAW_BYTES   2352
#define PORT_DISC_DATA_BYTES  2048
#define PORT_DISC_DATA_OFFSET 24

/* A file or directory of the file system: its path from the root, without
 * the version (";1"), its first sector and the size its record gives. */
typedef struct port_disc_file {
    char path[128];
    uint32_t lba;
    uint32_t size;
    int directory;
} port_disc_file_t;

int port_disc_open(const char* path);
void port_disc_close(void);
uint32_t port_disc_sectors(void);
int port_disc_read_raw(uint32_t lba, uint8_t raw[PORT_DISC_RAW_BYTES]);
int port_disc_read(uint32_t lba, uint32_t count, void* dest);
int port_disc_file_count(void);
const port_disc_file_t* port_disc_file(int index);
const port_disc_file_t* port_disc_find(const char* path);

#endif
