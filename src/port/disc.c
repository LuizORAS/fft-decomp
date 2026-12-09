/* The player's disc (disc.h): a raw image of 2352-byte sectors, read sector
 * by sector, and its ISO 9660 file system, walked once when the image
 * opens. */
#include "disc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The primary volume descriptor's sector, and its root directory's record. */
#define VOLUME_LBA  16
#define VOLUME_ROOT 156
/* A directory record: its length (byte 0), its first sector, its size, its
 * flags and its name. */
#define RECORD_EXTENT      2
#define RECORD_SIZE        10
#define RECORD_FLAGS       25
#define RECORD_NAME_LENGTH 32
#define RECORD_NAME        33
#define RECORD_MIN_BYTES   34
#define RECORD_DIRECTORY   0x02
/* ISO 9660 nests directories 8 levels deep at most: a deeper one is a
 * damaged image's, one that holds itself, say. */
#define MAX_DEPTH 8

static FILE* image;
static uint32_t sectors;
static port_disc_file_t* files;
static int file_count;
static int file_room;
static const char* image_path;

static const uint8_t sync_pattern[12] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };

static void say(const char* what) {
    fprintf(stderr, "port: %s: %s\n", image_path, what);
}

static uint32_t le32(const uint8_t* bytes) {
    return bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

int port_disc_read_raw(uint32_t lba, uint8_t raw[PORT_DISC_RAW_BYTES]) {
    if (image == NULL || lba >= sectors) {
        return -1;
    }
    if (fseek(image, (long)lba * PORT_DISC_RAW_BYTES, SEEK_SET) != 0
        || fread(raw, PORT_DISC_RAW_BYTES, 1, image) != 1) {
        return -1;
    }
    return 0;
}

/* Reads the user data of count Form 1 sectors from lba. */
int port_disc_read(uint32_t lba, uint32_t count, void* dest) {
    uint8_t raw[PORT_DISC_RAW_BYTES];
    uint8_t* out = dest;
    uint32_t index;

    for (index = 0; index < count; index++) {
        if (port_disc_read_raw(lba + index, raw) != 0) {
            return -1;
        }
        memcpy(out + index * PORT_DISC_DATA_BYTES, raw + PORT_DISC_DATA_OFFSET, PORT_DISC_DATA_BYTES);
    }
    return 0;
}

static int add_file(const char* path, uint32_t lba, uint32_t size, int directory) {
    if (file_count == file_room) {
        int room = file_room ? file_room * 2 : 256;
        port_disc_file_t* grown = realloc(files, (size_t)room * sizeof(*files));
        if (grown == NULL) {
            say("out of memory");
            return -1;
        }
        files = grown;
        file_room = room;
    }
    snprintf(files[file_count].path, sizeof(files[file_count].path), "%s", path);
    files[file_count].lba = lba;
    files[file_count].size = size;
    files[file_count].directory = directory;
    file_count++;
    return 0;
}

/* Adds the files and directories of the directory at extent, of size bytes,
 * whose path is prefix, and those of each directory in it. */
static int walk(const char* prefix, uint32_t extent, uint32_t size, int depth) {
    uint8_t data[PORT_DISC_DATA_BYTES];
    uint32_t sector;

    if (depth > MAX_DEPTH) {
        say("its file system nests directories past 8 levels: the image is damaged");
        return -1;
    }
    for (sector = 0; sector < (size + PORT_DISC_DATA_BYTES - 1) / PORT_DISC_DATA_BYTES; sector++) {
        int offset;
        int length;
        if (port_disc_read(extent + sector, 1, data) != 0) {
            say("a directory of its file system lies past its end");
            return -1;
        }
        /* A record never crosses a sector: a zero length ends the sector's. */
        for (offset = 0; offset < PORT_DISC_DATA_BYTES && (length = data[offset]) != 0; offset += length) {
            const uint8_t* record = data + offset;
            int name_length = record[RECORD_NAME_LENGTH];
            char path[sizeof(files->path)];
            int path_length;
            int name_end;

            if (length < RECORD_MIN_BYTES || offset + length > PORT_DISC_DATA_BYTES
                || RECORD_NAME + name_length > length) {
                say("a directory record of its file system is damaged");
                return -1;
            }
            if (name_length == 1 && record[RECORD_NAME] <= 1) {
                continue; /* the directory itself and its parent */
            }
            for (name_end = 0; name_end < name_length && record[RECORD_NAME + name_end] != ';'; name_end++) { }
            path_length = snprintf(path, sizeof(path), "%s%s%.*s", prefix, *prefix ? "/" : "", name_end,
                (const char*)record + RECORD_NAME);
            if (path_length < 0 || path_length >= (int)sizeof(path)) {
                say("a path of its file system runs past 127 bytes");
                return -1;
            }
            if (add_file(path, le32(record + RECORD_EXTENT), le32(record + RECORD_SIZE),
                    (record[RECORD_FLAGS] & RECORD_DIRECTORY) != 0)
                != 0) {
                return -1;
            }
            if ((record[RECORD_FLAGS] & RECORD_DIRECTORY)
                && walk(path, le32(record + RECORD_EXTENT), le32(record + RECORD_SIZE), depth + 1) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

static int compare_paths(const void* a, const void* b) {
    return strcmp(((const port_disc_file_t*)a)->path, ((const port_disc_file_t*)b)->path);
}

/* Opens the raw image at path and walks its file system; says why when it
 * cannot. */
int port_disc_open(const char* path) {
    uint8_t raw[PORT_DISC_RAW_BYTES];
    const uint8_t* volume = raw + PORT_DISC_DATA_OFFSET;
    long length;

    port_disc_close();
    image_path = path;
    image = fopen(path, "rb");
    if (image == NULL) {
        say("cannot be opened");
        return -1;
    }
    if (fseek(image, 0, SEEK_END) != 0 || (length = ftell(image)) < 0) {
        say("cannot be read");
        port_disc_close();
        return -1;
    }
    if (length % PORT_DISC_RAW_BYTES != 0 || length / PORT_DISC_RAW_BYTES <= VOLUME_LBA) {
        say("is no raw image of 2352-byte sectors (a BIN)");
        port_disc_close();
        return -1;
    }
    sectors = (uint32_t)(length / PORT_DISC_RAW_BYTES);
    if (port_disc_read_raw(VOLUME_LBA, raw) != 0 || memcmp(raw, sync_pattern, sizeof(sync_pattern)) != 0
        || raw[15] != 2) {
        say("its sector 16 is no Mode 2 sector: the image is no PlayStation disc's");
        port_disc_close();
        return -1;
    }
    if (volume[0] != 1 || memcmp(volume + 1, "CD001", 5) != 0) {
        say("has no ISO 9660 volume");
        port_disc_close();
        return -1;
    }
    if (walk("", le32(volume + VOLUME_ROOT + RECORD_EXTENT), le32(volume + VOLUME_ROOT + RECORD_SIZE), 0) != 0) {
        port_disc_close();
        return -1;
    }
    qsort(files, (size_t)file_count, sizeof(*files), compare_paths);
    return 0;
}

void port_disc_close(void) {
    if (image != NULL) {
        fclose(image);
    }
    image = NULL;
    sectors = 0;
    free(files);
    files = NULL;
    file_count = file_room = 0;
}

uint32_t port_disc_sectors(void) {
    return sectors;
}

/* The files and directories, sorted by path. */
int port_disc_file_count(void) {
    return file_count;
}

const port_disc_file_t* port_disc_file(int index) {
    return index >= 0 && index < file_count ? &files[index] : NULL;
}

const port_disc_file_t* port_disc_find(const char* path) {
    port_disc_file_t key;

    if (files == NULL) {
        return NULL;
    }
    snprintf(key.path, sizeof(key.path), "%s", path);
    return bsearch(&key, files, (size_t)file_count, sizeof(*files), compare_paths);
}
