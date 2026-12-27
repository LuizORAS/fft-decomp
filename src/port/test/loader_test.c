/* The test of the loader (loader.c), which make build EDITION=port builds
 * and runs on linux32: SHA-256 over FIPS 180's examples and the empty
 * message; a synthetic disc, written to DIR/loader_synthetic.bin (which the
 * program's test then runs), whose modules hold zeros and the original's
 * function words, one word naming another function and one naming none,
 * with a file the original lacks and a module's record 4 bytes longer; and,
 * given BIN, the player's disc, which must be the original.
 * Each disc must come out of the loader as the test expects it, sector by
 * sector, and MAIN in the PS1's RAM, with the switches of the Developer's
 * Cut's changes on and off; over BIN, each switch must turn its own data edits
 * and no other, from the next read of their files. A small copy of BIN,
 * DIR/loader_altered.bin, removed at the end, then has a byte under one edit
 * changed at a time: the edits of that switch in that file must all be
 * skipped, and no other.
 *
 *   fft_loader_test DIR [BIN]
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "changes.h"
#include "disc.h"
#include "loader.h"
#include "loader_table.h"
#include "memory.h"
#include "sha256.h"

#define EXE_HEADER_BYTES 0x800
#define RAM_START        0x80000000u
#define MAX_DIRS         16

static int failures;

static void fail(const char* format, ...) __attribute__((format(printf, 1, 2)));

static void fail(const char* format, ...) {
    va_list args;

    failures++;
    va_start(args, format);
    fputs("loader test: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
}

/* The test's native addresses: none for every seventh row, which waits for
 * a body. */
uint32_t port_loader_native(int row) {
    return row % 7 == 0 ? 0 : 0x40000000u + (uint32_t)row * 16;
}

/* The changed functions, which the program's test turns (testPortSettings in tools/): none here. */
const port_changed_function_t port_changed_functions[] = { { 0, 0, NULL, NULL } };
const int port_changed_function_count = 0;
void (*port_changed_targets[])(void) = { NULL };

/* Turns a switch, a group or all. */
static void turn(const char* name, int on) {
    if (port_changes_set(name, on) != 0) {
        fail("no switch, no group and not all: %s", name);
    }
}

static uint32_t le32(const uint8_t* bytes) {
    return bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static void put32(uint8_t* bytes, uint32_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static uint32_t sectors_of(uint32_t size) {
    return (size + PORT_DISC_DATA_BYTES - 1) / PORT_DISC_DATA_BYTES;
}

/* SHA-256 over FIPS 180's examples, whole and in pieces. */
static void test_sha256(void) {
    static const struct {
        const char* text;
        const char* digest;
    } examples[] = {
        { "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
        { "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
        { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
    };
    uint8_t digest[32];
    char text[65];
    port_sha256_t sha;
    size_t index;
    int i;

    for (index = 0; index < sizeof(examples) / sizeof(examples[0]); index++) {
        size_t length = strlen(examples[index].text);
        size_t split;
        for (split = 0; split <= length; split++) {
            port_sha256_init(&sha);
            port_sha256_update(&sha, examples[index].text, split);
            port_sha256_update(&sha, examples[index].text + split, length - split);
            port_sha256_final(&sha, digest);
            for (i = 0; i < 32; i++) {
                sprintf(text + i * 2, "%02x", digest[i]);
            }
            if (strcmp(text, examples[index].digest) != 0) {
                fail("SHA-256 of \"%s\" split at %u: %s", examples[index].text, (unsigned)split, text);
            }
        }
    }
    port_sha256_init(&sha);
    for (index = 0; index < 1000; index++) {
        static const char thousand[]
            = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
              "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        port_sha256_update(&sha, thousand, 1000);
    }
    port_sha256_final(&sha, digest);
    for (i = 0; i < 32; i++) {
        sprintf(text + i * 2, "%02x", digest[i]);
    }
    if (strcmp(text, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") != 0) {
        fail("SHA-256 of a million a: %s", text);
    }
}

/* The row whose function starts at addr in module, or -1. */
static int row_at(int module, uint32_t addr) {
    const port_loader_module_t* m = &port_loader_modules[module];
    int row;

    for (row = m->first_row; row < m->first_row + m->rows; row++) {
        if (port_loader_rows[row].addr == addr) {
            return row;
        }
    }
    return -1;
}

/* Writes into image, a module's file as the disc holds it, the value the
 * loader should give each of its function words, and counts them. */
static void expect_words(int module, uint8_t* image, uint32_t size, port_loader_summary_t* counts) {
    const port_loader_module_t* m = &port_loader_modules[module];
    int index;

    for (index = m->first_word; index < m->first_word + m->words; index++) {
        const port_loader_word_t* word = &port_loader_words[index];
        const port_loader_row_t* named = &port_loader_rows[word->row];
        uint32_t offset = word->addr - m->load;
        int row;

        if (offset + 4 > size) {
            counts->words_unknown++;
            continue;
        }
        row = row_at(named->module, le32(image + offset));
        if (row < 0) {
            counts->words_unknown++;
            continue;
        }
        if (row != word->row) {
            counts->words_followed++;
        }
        if (port_loader_native(row) == 0) {
            counts->words_without_body++;
            continue;
        }
        counts->words_native++;
        put32(image + offset, port_loader_native(row));
    }
}

/* Whether image, the file path as the disc holds it, has the original bytes
 * of every edit of a switch in it. */
static int takes_edits(const char* path, const uint8_t* image, uint32_t size, int switch_index) {
    int index;

    for (index = 0; index < port_loader_edit_count; index++) {
        const port_loader_edit_t* edit = &port_loader_edits[index];
        uint8_t digest[32];

        if (edit->switch_index != switch_index || strcmp(edit->file, path) != 0) {
            continue;
        }
        if (edit->offset + edit->length > size) {
            return 0;
        }
        port_sha256(image + edit->offset, edit->length, digest);
        if (memcmp(digest, edit->hash, 8) != 0) {
            return 0;
        }
    }
    return 1;
}

/* Applies to image, the file path as the disc holds it, the edits of each
 * switch that is on and whose original bytes it holds, all of them, and
 * counts them, on or off. */
static void expect_edits(const char* path, uint8_t* image, uint32_t size, port_loader_summary_t* counts) {
    uint8_t* disc = malloc((size_t)size + 1);
    int index;

    if (disc == NULL) {
        fail("%s: no memory for a copy", path);
        return;
    }
    memcpy(disc, image, size);
    for (index = 0; index < port_loader_edit_count; index++) {
        const port_loader_edit_t* edit = &port_loader_edits[index];

        if (strcmp(edit->file, path) != 0) {
            continue;
        }
        if (!takes_edits(path, disc, size, edit->switch_index)) {
            counts->edits_skipped++;
            continue;
        }
        counts->edits_ready++;
        if (port_switch_on[edit->switch_index]) {
            memcpy(image + edit->offset, edit->bytes, edit->length);
        }
    }
    free(disc);
}

/* Reads a file through the loader, sector by sector, and compares it with
 * what the test expects. */
static void compare_file(const char* what, const port_disc_file_t* file, const uint8_t* expected) {
    uint8_t* read = malloc((size_t)(sectors_of(file->size) + 1) * PORT_DISC_DATA_BYTES);
    uint32_t offset;

    if (read == NULL || port_loader_read(file->lba, sectors_of(file->size), read) != 0) {
        fail("%s: %s cannot be read through the loader", what, file->path);
        free(read);
        return;
    }
    for (offset = 0; offset < file->size; offset++) {
        if (read[offset] != expected[offset]) {
            fail("%s: %s+0x%x reads 0x%02x through the loader, the test expects 0x%02x", what, file->path,
                (unsigned)offset, read[offset], expected[offset]);
            break;
        }
    }
    free(read);
}

/* Checks MAIN in the PS1's RAM: its text as the test expects it, then the
 * start-up's work. */
static void compare_main(const char* what, const uint8_t* expected, uint32_t size) {
    const port_loader_module_t* m = &port_loader_modules[port_loader_main];
    const port_loader_crt_t* crt = &port_loader_crt;
    const uint8_t* ram = (const uint8_t*)(uintptr_t)(m->load + EXE_HEADER_BYTES);
    uint32_t text = le32(expected + 0x1c);
    uint32_t offset;
    uint32_t physical = crt->bss_end & 0x1fffffffu;
    uint32_t heap_size;

    if (text > size - EXE_HEADER_BYTES) {
        fail("%s: MAIN's text runs past its file", what);
        return;
    }
    for (offset = 0; offset < text; offset++) {
        uint32_t addr = m->load + EXE_HEADER_BYTES + offset;
        uint8_t want = addr >= crt->bss_start && addr < crt->bss_end ? 0 : expected[EXE_HEADER_BYTES + offset];
        if (addr - crt->heap_base < 4 || addr - crt->heap_size < 4) {
            continue; /* the start-up's, below */
        }
        if (ram[offset] != want) {
            fail("%s: MAIN's byte at 0x%08x is 0x%02x in RAM, the test expects 0x%02x", what, addr, ram[offset], want);
            break;
        }
    }
    heap_size
        = le32(expected + (crt->ram_size - m->load)) - 8 - le32(expected + (crt->stack_size - m->load)) - physical;
    if (*(uint32_t*)(uintptr_t)crt->heap_base != (physical | RAM_START)
        || *(uint32_t*)(uintptr_t)crt->heap_size != heap_size) {
        fail("%s: the heap at 0x%08x, 0x%x bytes, where the start-up gives 0x%08x, 0x%x", what,
            *(uint32_t*)(uintptr_t)crt->heap_base, *(uint32_t*)(uintptr_t)crt->heap_size, physical | RAM_START,
            heap_size);
    }
}

/* Compares the loader's counts with the test's. */
static int same_counts(const char* what, const port_loader_summary_t* want) {
    static const struct {
        const char* name;
        size_t offset;
    } counts[] = {
        { "files missing", offsetof(port_loader_summary_t, files_missing) },
        { "files added", offsetof(port_loader_summary_t, files_added) },
        { "files moved", offsetof(port_loader_summary_t, files_moved) },
        { "files resized", offsetof(port_loader_summary_t, files_resized) },
        { "modules differing", offsetof(port_loader_summary_t, modules_differing) },
        { "functions differing", offsetof(port_loader_summary_t, functions_differing) },
        { "rodata differing", offsetof(port_loader_summary_t, rodata_differing) },
        { "words native", offsetof(port_loader_summary_t, words_native) },
        { "words without a body", offsetof(port_loader_summary_t, words_without_body) },
        { "words unknown", offsetof(port_loader_summary_t, words_unknown) },
        { "words followed", offsetof(port_loader_summary_t, words_followed) },
        { "edits ready", offsetof(port_loader_summary_t, edits_ready) },
        { "edits skipped", offsetof(port_loader_summary_t, edits_skipped) },
    };
    const port_loader_summary_t* got = port_loader_summary();
    size_t index;
    int same = 1;

    if (sizeof(counts) / sizeof(counts[0]) * sizeof(int) != sizeof(port_loader_summary_t)) {
        fail("the test compares %u of the loader's counts, which are %u",
            (unsigned)(sizeof(counts) / sizeof(counts[0])), (unsigned)(sizeof(port_loader_summary_t) / sizeof(int)));
    }
    for (index = 0; index < sizeof(counts) / sizeof(counts[0]); index++) {
        int left = *(const int*)((const char*)got + counts[index].offset);
        int right = *(const int*)((const char*)want + counts[index].offset);
        if (left != right) {
            fail("%s: %s: the loader says %d, the test expects %d", what, counts[index].name, left, right);
            same = 0;
        }
    }
    return same;
}

/* One directory of the synthetic disc, and the modules whose files it
 * holds. */
typedef struct dir {
    char name[32]; /* "" for the root */
    uint32_t lba;
    uint32_t sectors;
    int count;
    int* modules;
} dir_t;

static dir_t dirs[MAX_DIRS];
static int dir_count;
/* A file the original disc lacks, in the root, and a module whose record
 * gives 4 bytes more than its file (in its last sector's room). */
static const char extra_name[] = "EXTRA.BIN;1";
static uint32_t extra_lba;
static int resized_module = -1;

static uint8_t bcd(uint32_t value) {
    return (uint8_t)(value / 10 * 16 + value % 10);
}

static void write_sector(FILE* out, uint32_t lba, const uint8_t* data) {
    static const uint8_t sync_pattern[12] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    uint8_t raw[PORT_DISC_RAW_BYTES];
    uint32_t msf = lba + 150;

    memset(raw, 0, sizeof(raw));
    memcpy(raw, sync_pattern, sizeof(sync_pattern));
    raw[12] = bcd(msf / 75 / 60);
    raw[13] = bcd(msf / 75 % 60);
    raw[14] = bcd(msf % 75);
    raw[15] = 2;
    raw[18] = raw[22] = 0x08; /* the subheader's submode: data */
    if (data != NULL) {
        memcpy(raw + PORT_DISC_DATA_OFFSET, data, PORT_DISC_DATA_BYTES);
    }
    fwrite(raw, sizeof(raw), 1, out);
}

/* Puts a directory record in a directory's sectors at *used, moving to the
 * next sector when it does not fit, and returns the sectors used so far. */
static uint32_t put_record(uint8_t* sectors, uint32_t* sector, uint32_t* used, const char* name, int name_length,
    uint32_t lba, uint32_t size, int directory) {
    uint32_t length = 33 + (uint32_t)name_length + (name_length % 2 == 0);
    uint8_t* record;

    if (*used + length > PORT_DISC_DATA_BYTES) {
        (*sector)++;
        *used = 0;
    }
    if (sectors != NULL) {
        record = sectors + *sector * PORT_DISC_DATA_BYTES + *used;
        record[0] = (uint8_t)length;
        put32(record + 2, lba);
        put32(record + 10, size);
        record[25] = directory ? 0x02 : 0;
        record[28] = 1;
        record[32] = (uint8_t)name_length;
        memcpy(record + 33, name, (size_t)name_length);
    }
    *used += length;
    return *sector + 1;
}

/* Lays out a directory's records (into sectors, when not NULL) and returns
 * the sectors they take. */
static uint32_t lay_out(int index, uint8_t* sectors, const uint32_t* file_lba) {
    dir_t* dir = &dirs[index];
    uint32_t sector = 0;
    uint32_t used = 0;
    uint32_t taken = 0;
    int entry;

    taken = put_record(sectors, &sector, &used, "\0", 1, dir->lba, dir->sectors * PORT_DISC_DATA_BYTES, 1);
    taken = put_record(sectors, &sector, &used, "\1", 1, dirs[0].lba, dirs[0].sectors * PORT_DISC_DATA_BYTES, 1);
    if (index == 0) {
        for (entry = 1; entry < dir_count; entry++) {
            taken = put_record(sectors, &sector, &used, dirs[entry].name, (int)strlen(dirs[entry].name),
                dirs[entry].lba, dirs[entry].sectors * PORT_DISC_DATA_BYTES, 1);
        }
        taken = put_record(
            sectors, &sector, &used, extra_name, (int)strlen(extra_name), extra_lba, PORT_DISC_DATA_BYTES, 0);
    }
    for (entry = 0; entry < dir->count; entry++) {
        const port_loader_module_t* m = &port_loader_modules[dir->modules[entry]];
        const char* slash = strchr(m->file, '/');
        char name[64];
        snprintf(name, sizeof(name), "%s;1", slash ? slash + 1 : m->file);
        taken = put_record(sectors, &sector, &used, name, (int)strlen(name), file_lba[dir->modules[entry]],
            m->size + (dir->modules[entry] == resized_module ? 4 : 0), 0);
    }
    return taken;
}

/* The synthetic disc: the modules' files, past the directories, each
 * holding zeros and the original's function words; MAIN has a PS-X EXE
 * header, the RAM's and stack's sizes, and its cleared area filled; the
 * first module with two words has one naming another function of the
 * named one's module, and one naming none; one file more is in the root,
 * and one module's record says 4 bytes more. Returns each module's image. */
static uint8_t** write_synthetic(const char* path, uint32_t* file_lba, port_loader_summary_t* want) {
    const port_loader_crt_t* crt = &port_loader_crt;
    uint8_t** images = calloc((size_t)port_loader_module_count, sizeof(*images));
    uint8_t volume[PORT_DISC_DATA_BYTES];
    uint32_t lba;
    int changed = 0;
    int index;
    FILE* out;

    if (images == NULL) {
        return NULL;
    }
    dir_count = 1;
    for (index = 0; index < port_loader_module_count && resized_module < 0; index++) {
        uint32_t last = port_loader_modules[index].size % PORT_DISC_DATA_BYTES;
        if (index != port_loader_main && last != 0 && last <= PORT_DISC_DATA_BYTES - 4) {
            resized_module = index;
        }
    }
    for (index = 0; index < port_loader_module_count; index++) {
        const char* file = port_loader_modules[index].file;
        const char* slash = strchr(file, '/');
        dir_t* dir = &dirs[0];
        int found;
        if (slash != NULL) {
            if (strchr(slash + 1, '/') != NULL || (size_t)(slash - file) >= sizeof(dirs[0].name)) {
                fail("%s: the synthetic disc holds one level of directories", file);
                return NULL;
            }
            for (found = 1; found < dir_count && strncmp(dirs[found].name, file, (size_t)(slash - file)) != 0;
                found++) { }
            if (found == dir_count) {
                if (dir_count == MAX_DIRS) {
                    fail("more than %d directories", MAX_DIRS);
                    return NULL;
                }
                snprintf(dirs[dir_count].name, sizeof(dirs[0].name), "%.*s", (int)(slash - file), file);
                dir_count++;
            }
            dir = &dirs[found];
        }
        if (dir->modules == NULL) {
            dir->modules = malloc((size_t)port_loader_module_count * sizeof(int));
            dir->count = 0;
        }
        dir->modules[dir->count++] = index;
    }
    lba = 18;
    for (index = 0; index < dir_count; index++) {
        dirs[index].lba = lba;
        dirs[index].sectors = 1;
        dirs[index].sectors = lay_out(index, NULL, file_lba);
        lba += dirs[index].sectors;
    }
    for (index = 0; index < port_loader_module_count; index++) {
        uint32_t sectors = sectors_of(port_loader_modules[index].size);
        file_lba[index] = lba;
        lba += sectors ? sectors : 1;
    }
    extra_lba = lba;
    out = fopen(path, "wb");
    if (out == NULL) {
        fail("%s cannot be written", path);
        return NULL;
    }
    for (index = 0; index < 16; index++) {
        write_sector(out, (uint32_t)index, NULL);
    }
    memset(volume, 0, sizeof(volume));
    volume[0] = 1;
    memcpy(volume + 1, "CD001", 5);
    volume[6] = 1;
    volume[156] = 34;
    put32(volume + 156 + 2, dirs[0].lba);
    put32(volume + 156 + 10, dirs[0].sectors * PORT_DISC_DATA_BYTES);
    volume[156 + 25] = 0x02;
    volume[156 + 32] = 1;
    write_sector(out, 16, volume);
    memset(volume, 0, sizeof(volume));
    volume[0] = 255;
    memcpy(volume + 1, "CD001", 5);
    write_sector(out, 17, volume);
    for (index = 0; index < dir_count; index++) {
        uint8_t* sectors = calloc(dirs[index].sectors, PORT_DISC_DATA_BYTES);
        uint32_t sector;
        lay_out(index, sectors, file_lba);
        for (sector = 0; sector < dirs[index].sectors; sector++) {
            write_sector(out, dirs[index].lba + sector, sectors + sector * PORT_DISC_DATA_BYTES);
        }
        free(sectors);
    }
    for (index = 0; index < port_loader_module_count; index++) {
        const port_loader_module_t* m = &port_loader_modules[index];
        uint32_t sectors = sectors_of(m->size);
        uint8_t* image = calloc(sectors ? sectors : 1, PORT_DISC_DATA_BYTES);
        int word;
        uint32_t sector;

        images[index] = image;
        for (word = m->first_word; word < m->first_word + m->words; word++) {
            put32(image + (port_loader_words[word].addr - m->load), port_loader_rows[port_loader_words[word].row].addr);
        }
        if (index == port_loader_main) {
            memcpy(image, "PS-X EXE", 8);
            put32(image + 0x18, m->load + EXE_HEADER_BYTES);
            put32(image + 0x1c, m->size - EXE_HEADER_BYTES);
            memset(image + (crt->bss_start - m->load), 0xa5, crt->bss_end - crt->bss_start);
            put32(image + (crt->ram_size - m->load), 0x200000);
            put32(image + (crt->stack_size - m->load), 0x1000);
        }
        if (!changed && m->words >= 2) {
            const port_loader_word_t* first = &port_loader_words[m->first_word];
            const port_loader_module_t* named = &port_loader_modules[port_loader_rows[first->row].module];
            if (named->rows >= 2) {
                int other = named->first_row == first->row ? named->first_row + 1 : named->first_row;
                put32(image + (first->addr - m->load), port_loader_rows[other].addr);
                put32(image + (port_loader_words[m->first_word + 1].addr - m->load), 1);
                changed = 1;
            }
        }
        for (sector = 0; sector < (sectors ? sectors : 1); sector++) {
            write_sector(out, file_lba[index] + sector, image + sector * PORT_DISC_DATA_BYTES);
        }
    }
    write_sector(out, extra_lba, NULL);
    if (fclose(out) != 0) {
        fail("%s cannot be written", path);
        return NULL;
    }
    if (!changed) {
        fail("no module has two function words to change");
    }
    if (resized_module < 0) {
        fail("no module has 4 bytes of room in its last sector");
    }
    want->files_added = 1;
    want->files_resized = resized_module < 0 ? 0 : 1;
    for (index = 0; index < port_loader_file_count; index++) {
        int module;
        for (module = 0; module < port_loader_module_count; module++) {
            if (strcmp(port_loader_files[index].path, port_loader_modules[module].file) == 0) {
                break;
            }
        }
        if (module == port_loader_module_count) {
            want->files_missing++;
        } else if (port_loader_files[index].lba != file_lba[module]) {
            want->files_moved++;
        }
    }
    for (index = 0; index < port_loader_edit_count; index++) {
        int module;
        for (module = 0; module < port_loader_module_count; module++) {
            if (strcmp(port_loader_edits[index].file, port_loader_modules[module].file) == 0) {
                break;
            }
        }
        if (module == port_loader_module_count) {
            want->edits_skipped++; /* its file is not on the synthetic disc */
        }
    }
    return images;
}

/* The counts of a module that differs from the original: its functions and
 * .rodata whose bytes differ. */
static void expect_rows(int module, const uint8_t* image, port_loader_summary_t* want) {
    const port_loader_module_t* m = &port_loader_modules[module];
    uint8_t digest[32];
    int row;

    port_sha256(image, m->size, digest);
    if (memcmp(digest, m->sha256, 32) == 0) {
        return;
    }
    want->modules_differing++;
    for (row = m->first_row; row < m->first_row + m->rows; row++) {
        const port_loader_row_t* r = &port_loader_rows[row];
        int rodata;
        port_sha256(image + (r->addr - m->load), r->size, digest);
        want->functions_differing += memcmp(digest, r->hash, 8) != 0;
        for (rodata = r->first_rodata; rodata < r->first_rodata + r->rodata; rodata++) {
            const port_loader_rodata_t* data = &port_loader_rodata[rodata];
            port_sha256(image + (data->addr - m->load), data->size, digest);
            want->rodata_differing += memcmp(digest, data->hash, 8) != 0;
        }
    }
}

/* Starts the loader over the synthetic disc, with every switch on or off, and
 * compares its counts, each module and MAIN in RAM with what the test
 * expects. */
static void check_synthetic(
    const char* path, const char* report_path, uint8_t** images, const port_loader_summary_t* want, int on) {
    const char* what = on ? "the synthetic disc" : "the synthetic disc, every switch off";
    FILE* report = fopen(report_path, "w");
    int index;

    if (report == NULL || port_loader_start(path, report) != 0) {
        fail("the loader refuses %s, %s", what, path);
    } else if (same_counts(what, want)) {
        for (index = 0; index < port_loader_module_count; index++) {
            const port_disc_file_t* file = port_disc_find(port_loader_modules[index].file);
            if (file == NULL) {
                fail("%s: %s is missing", what, port_loader_modules[index].file);
                continue;
            }
            compare_file(what, file, images[index]);
        }
        compare_main(what, images[port_loader_main], port_loader_modules[port_loader_main].size);
    }
    if (report != NULL) {
        fclose(report);
    }
    port_disc_close();
}

/* The synthetic disc through the loader twice: with every switch off, then on,
 * which applies the edits that replace zeros. */
static void test_synthetic(const char* dir) {
    char path[1024];
    char report_path[1024];
    port_loader_summary_t want;
    port_loader_summary_t counted;
    uint32_t* file_lba = calloc((size_t)port_loader_module_count, sizeof(uint32_t));
    uint8_t** images;
    int index;

    memset(&want, 0, sizeof(want));
    snprintf(path, sizeof(path), "%s/loader_synthetic.bin", dir);
    snprintf(report_path, sizeof(report_path), "%s/loader_synthetic.txt", dir);
    images = write_synthetic(path, file_lba, &want);
    if (images == NULL) {
        return;
    }
    for (index = 0; index < port_loader_module_count; index++) {
        expect_rows(index, images[index], &want);
        expect_words(index, images[index], port_loader_modules[index].size, &want);
    }
    turn("all", 0);
    for (index = 0; index < port_loader_module_count; index++) {
        expect_edits(port_loader_modules[index].file, images[index], port_loader_modules[index].size, &want);
    }
    check_synthetic(path, report_path, images, &want, 0);
    turn("all", 1);
    memset(&counted, 0, sizeof(counted));
    for (index = 0; index < port_loader_module_count; index++) {
        expect_edits(port_loader_modules[index].file, images[index], port_loader_modules[index].size, &counted);
    }
    check_synthetic(path, report_path, images, &want, 1);
    if (failures == 0) {
        printf("loader test: a synthetic disc of the %d modules and one file more: %d files missing, %d added, %d "
               "moved, %d resized; %d function words hold the port's function, %d wait for a body, %d name another, "
               "%d name none; %d data edits follow their switches\n",
            port_loader_module_count, want.files_missing, want.files_added, want.files_moved, want.files_resized,
            want.words_native, want.words_without_body, want.words_followed, want.words_unknown, want.edits_ready);
    }
    for (index = 0; index < port_loader_module_count; index++) {
        free(images[index]);
    }
    free(images);
    free(file_lba);
}

/* The module whose file is path, or -1. */
static int module_of(const char* path) {
    int module;

    for (module = 0; module < port_loader_module_count; module++) {
        if (strcmp(port_loader_modules[module].file, path) == 0) {
            return module;
        }
    }
    return -1;
}

/* A file of the player's disc as the loader should give it with the switches
 * as they stand, or NULL. */
static uint8_t* expect_file(const char* bin, const port_disc_file_t* file, port_loader_summary_t* counts) {
    int module = module_of(file->path);
    uint8_t* image = malloc((size_t)(sectors_of(file->size) + 1) * PORT_DISC_DATA_BYTES);

    if (image == NULL || port_disc_read(file->lba, sectors_of(file->size), image) != 0) {
        fail("%s: %s cannot be read", bin, file->path);
        free(image);
        return NULL;
    }
    if (module >= 0) {
        expect_words(module, image, file->size, counts);
    }
    expect_edits(file->path, image, file->size, counts);
    return image;
}

/* The next file an edit changes after *edit, which moves to it, or NULL: each
 * file once, at its first edit. */
static const port_disc_file_t* next_edited_file(const char* bin, int* edit) {
    while (++*edit < port_loader_edit_count) {
        const char* path = port_loader_edits[*edit].file;
        const port_disc_file_t* file = port_disc_find(path);
        int earlier = 0;

        while (earlier < *edit && strcmp(port_loader_edits[earlier].file, path) != 0) {
            earlier++;
        }
        if (earlier < *edit) {
            continue;
        }
        if (file != NULL) {
            return file;
        }
        fail("%s: %s is missing", bin, path);
    }
    return NULL;
}

/* The player's disc, which must be the original, with every switch on or off:
 * every module comes out of the loader with the port's functions in its words
 * and, on, the edits in its bytes, as does each other file an edit changes. */
static void test_original(const char* bin, int on) {
    const port_disc_file_t* file;
    port_loader_summary_t want;
    int index, edit = -1;

    memset(&want, 0, sizeof(want));
    turn("all", on);
    if (port_loader_start(bin, stdout) != 0) {
        fail("the loader refuses %s", bin);
        return;
    }
    for (index = 0; index < port_loader_module_count; index++) {
        const port_loader_module_t* m = &port_loader_modules[index];
        uint8_t* image;
        file = port_disc_find(m->file);
        if (file == NULL || file->size != m->size) {
            fail("%s: %s is missing or of another size", bin, m->file);
            continue;
        }
        image = expect_file(bin, file, &want);
        if (image != NULL) {
            compare_file(bin, file, image);
            if (index == port_loader_main) {
                compare_main(bin, image, file->size);
            }
        }
        free(image);
    }
    while ((file = next_edited_file(bin, &edit)) != NULL) {
        uint8_t* image = module_of(file->path) < 0 ? expect_file(bin, file, &want) : NULL;
        if (image != NULL) {
            compare_file(bin, file, image);
        }
        free(image);
    }
    if (same_counts(bin, &want) && want.edits_ready != port_loader_edit_count) {
        fail("%s: %d of the %d edits apply", bin, want.edits_ready, port_loader_edit_count);
    }
    if (want.words_unknown || want.words_followed) {
        fail("%s: function words that differ from the original's", bin);
    }
    if (failures == 0 && !on) {
        printf("loader test: with every switch off, each module and each file the edits change has the disc's own "
               "bytes, save the function words\n");
    } else if (failures == 0) {
        printf("loader test: %s is the original disc; through the loader each of its %d modules holds the port's "
               "function in %d function words (%d wait for a body), and its files the %d edits\n",
            bin, port_loader_module_count, want.words_native, want.words_without_body, want.edits_ready);
    }
}

/* Reads each file an edit changes through the loader and compares it with what
 * the switches give as they stand. */
static void compare_edited_files(const char* what, const char* bin) {
    const port_disc_file_t* file;
    port_loader_summary_t counts;
    int edit = -1;

    memset(&counts, 0, sizeof(counts));
    while ((file = next_edited_file(bin, &edit)) != NULL) {
        uint8_t* image = expect_file(bin, file, &counts);
        if (image != NULL) {
            compare_file(what, file, image);
        }
        free(image);
    }
}

/* The player's disc while it is in use, as test_original left it with every
 * switch on: each switch that holds edits goes off, alone, and on again, and
 * the files follow from their next read. */
static void test_switches(const char* bin) {
    char what[128];
    int index, edit, turned = 0;

    turn("all", 1);
    for (index = 0; index < port_switch_count; index++) {
        const char* name = port_switches[index].name;
        for (edit = 0; edit < port_loader_edit_count && port_loader_edits[edit].switch_index != index; edit++) { }
        if (edit == port_loader_edit_count) {
            continue;
        }
        turned++;
        turn(name, 0);
        snprintf(what, sizeof(what), "%s off", name);
        compare_edited_files(what, bin);
        turn(name, 1);
        snprintf(what, sizeof(what), "%s on again", name);
        compare_edited_files(what, bin);
    }
    if (failures == 0) {
        printf("loader test: %d switches hold data edits; each, off alone and on again, turns its own from the next "
               "read of their files\n",
            turned);
    }
}

/* A read under way when the switches turn: it goes on with the edits it
 * began with, to its end, and the next read has them as they turned. */
static void test_read_under_way(const char* bin) {
    const port_disc_file_t* file;
    port_loader_summary_t counts;
    uint8_t raw[PORT_DISC_RAW_BYTES];
    int edit = -1, files = 0;

    memset(&counts, 0, sizeof(counts));
    turn("all", 1);
    while ((file = next_edited_file(bin, &edit)) != NULL) {
        uint8_t* image = expect_file(bin, file, &counts);
        uint8_t* after;
        uint32_t sector;

        for (sector = 0; image != NULL && sector < sectors_of(file->size); sector++) {
            uint32_t offset = sector * PORT_DISC_DATA_BYTES;
            uint32_t length = file->size - offset < PORT_DISC_DATA_BYTES ? file->size - offset : PORT_DISC_DATA_BYTES;
            if (sector == 1) {
                turn("all", 0);
            }
            if (port_loader_sector(file->lba + sector, raw) != 0
                || memcmp(raw + PORT_DISC_DATA_OFFSET, image + offset, length) != 0) {
                fail("%s: sector %u of a read that began with every switch on does not have their edits", file->path,
                    (unsigned)sector);
            }
        }
        files += sectors_of(file->size) > 1;
        turn("all", 0);
        after = expect_file(bin, file, &counts);
        if (after != NULL) {
            compare_file("the read after the switches turned", file, after);
        }
        free(image);
        free(after);
        turn("all", 1);
    }
    if (failures == 0) {
        printf("loader test: a read of each of the %d edited files of several sectors keeps the edits it began with "
               "when the switches turn, and the next one has none\n",
            files);
    }
}

/* Copies count raw sectors from lba of the open disc to their place in out. */
static int copy_sectors(FILE* out, uint32_t lba, uint32_t count) {
    uint8_t raw[PORT_DISC_RAW_BYTES];

    if (fseek(out, (long)lba * PORT_DISC_RAW_BYTES, SEEK_SET) != 0) {
        return -1;
    }
    for (; count > 0; count--, lba++) {
        if (port_disc_read_raw(lba, raw) != 0 || fwrite(raw, sizeof(raw), 1, out) != 1) {
            return -1;
        }
    }
    return 0;
}

/* Writes at path a copy of the player's disc, bin, with its volume, its
 * directories, the modules and the files the edits change alone: every other
 * sector is a hole of the file, which reads as zeros. */
static int write_small_copy(const char* bin, const char* path) {
    FILE* out;
    uint32_t first;
    int index, edit = -1, result;
    const port_disc_file_t* file;

    if (port_disc_open(bin) != 0) {
        return -1;
    }
    out = fopen(path, "wb");
    if (out == NULL) {
        port_disc_close();
        return -1;
    }
    first = port_disc_sectors();
    for (index = 0; index < port_disc_file_count(); index++) {
        if (port_disc_file(index)->lba < first) {
            first = port_disc_file(index)->lba;
        }
    }
    result = copy_sectors(out, 0, first); /* the volume and the root */
    for (index = 0; index < port_disc_file_count() && result == 0; index++) {
        file = port_disc_file(index);
        if (file->directory || module_of(file->path) >= 0) {
            result = copy_sectors(out, file->lba, sectors_of(file->size));
        }
    }
    while (result == 0 && (file = next_edited_file(bin, &edit)) != NULL) {
        result = copy_sectors(out, file->lba, sectors_of(file->size));
    }
    if (result == 0) {
        result = copy_sectors(out, port_disc_sectors() - 1, 1);
    }
    port_disc_close();
    return fclose(out) != 0 ? -1 : result;
}

/* Changes every bit of the byte at offset in the file at lba of the disc at path. */
static int flip_byte(const char* path, uint32_t lba, uint32_t offset) {
    long at = (long)(lba + offset / PORT_DISC_DATA_BYTES) * PORT_DISC_RAW_BYTES + PORT_DISC_DATA_OFFSET
        + (long)(offset % PORT_DISC_DATA_BYTES);
    FILE* disc = fopen(path, "r+b");
    int byte;

    if (disc == NULL) {
        return -1;
    }
    if (fseek(disc, at, SEEK_SET) != 0 || (byte = fgetc(disc)) == EOF || fseek(disc, at, SEEK_SET) != 0
        || fputc(byte ^ 0xff, disc) == EOF) {
        fclose(disc);
        return -1;
    }
    return fclose(disc);
}

/* Counts the lines of the report at path that hold text. */
static int count_lines(const char* path, const char* text) {
    char line[512];
    FILE* report = fopen(path, "r");
    int count = 0;

    while (report != NULL && fgets(line, sizeof(line), report) != NULL) {
        count += strstr(line, text) != NULL;
    }
    if (report != NULL) {
        fclose(report);
    }
    return count;
}

/* The altered copy, at path, with every switch on: the edits of altered's
 * switch in its file, count of them, are skipped, the report says so of each,
 * and every other edit is there. */
static void check_altered(const char* path, const char* report_path, const port_loader_edit_t* altered, int count) {
    const port_disc_file_t* file;
    port_loader_summary_t want;
    char what[256];
    int index, edit = -1;
    FILE* report = fopen(report_path, "w");
    int started = report != NULL && port_loader_start(path, report) == 0;

    memset(&want, 0, sizeof(want));
    snprintf(what, sizeof(what), "a copy altered at %s", altered->where);
    if (report != NULL) {
        fclose(report);
    }
    if (!started) {
        fail("the loader refuses %s", what);
        return;
    }
    if (count_lines(report_path, " is not applied: ") != count
        || count_lines(report_path, " is not applied: the bytes it replaces differ from the original's") != 1) {
        fail("%s: %s does not say of each of the %d edits why it is not applied", what, report_path, count);
    }
    for (index = 0; index < port_loader_module_count; index++) {
        const port_loader_module_t* m = &port_loader_modules[index];
        uint8_t* image;
        file = port_disc_find(m->file);
        image = file == NULL ? NULL : malloc((size_t)(sectors_of(file->size) + 1) * PORT_DISC_DATA_BYTES);
        if (image == NULL || port_disc_read(file->lba, sectors_of(file->size), image) != 0) {
            fail("%s: %s cannot be read", what, m->file);
            free(image);
            continue;
        }
        expect_rows(index, image, &want);
        free(image);
        image = expect_file(path, file, &want);
        if (image != NULL) {
            compare_file(what, file, image);
        }
        free(image);
    }
    while ((file = next_edited_file(path, &edit)) != NULL) {
        uint8_t* image = module_of(file->path) < 0 ? expect_file(path, file, &want) : NULL;
        if (image != NULL) {
            compare_file(what, file, image);
        }
        free(image);
    }
    if (same_counts(what, &want) && want.edits_skipped != count) {
        fail("%s: %d edits are skipped, not the %d of %s in %s", what, want.edits_skipped, count,
            port_switches[altered->switch_index].name, altered->file);
    }
}

/* A disc that differs from the original under one edit: for each switch with
 * several edits in a file, the last one's first byte changes in a copy of the
 * player's disc, and all of them are skipped; then the byte is put back. */
static void test_altered(const char* dir, const char* bin) {
    char path[1024];
    char report_path[1024];
    int index, groups = 0, edits = 0;

    snprintf(path, sizeof(path), "%s/loader_altered.bin", dir);
    snprintf(report_path, sizeof(report_path), "%s/loader_altered.txt", dir);
    if (write_small_copy(bin, path) != 0) {
        fail("%s cannot be written from %s", path, bin);
        remove(path);
        return;
    }
    turn("all", 1);
    for (index = 0; index < port_loader_edit_count; index++) {
        const port_loader_edit_t* edit = &port_loader_edits[index];
        uint32_t lba;
        int other, count = 0, last = index;

        for (other = 0; other < port_loader_edit_count; other++) {
            if (port_loader_edits[other].switch_index == edit->switch_index
                && strcmp(port_loader_edits[other].file, edit->file) == 0) {
                count++;
                last = other;
            }
        }
        if (last != index || count < 2) {
            continue;
        }
        if (port_disc_open(path) != 0 || port_disc_find(edit->file) == NULL) {
            fail("%s: %s is missing", path, edit->file);
            break;
        }
        lba = port_disc_find(edit->file)->lba;
        port_disc_close();
        if (flip_byte(path, lba, edit->offset) != 0) {
            fail("%s cannot be altered", path);
            break;
        }
        check_altered(path, report_path, edit, count);
        port_disc_close();
        if (flip_byte(path, lba, edit->offset) != 0) {
            fail("%s cannot be put back", path);
            break;
        }
        groups++;
        edits += count;
    }
    remove(path);
    if (failures == 0) {
        printf(
            "loader test: a disc altered under one edit skips every edit of its switch in that file and no other, in "
            "each of the %d files with several (%d edits)\n",
            groups, edits);
    }
}

/* The words of Sony's BIOS at the RAM's start, and 0 around them. */
static void test_bios_words(void) {
    static const uint32_t start[4] = { 0x00000003, 0x275A0C80, 0x03400008, 0 };
    const uint32_t* ram = (const uint32_t*)(uintptr_t)RAM_START;
    int i;

    port_loader_set_bios_words();
    for (i = 0; i < 0x200 / 4; i++) {
        uint32_t want = i < 4 ? start[i] : i == 0x60 / 4 ? 2 : i == 0x68 / 4 ? 0xFF : 0;
        if (ram[i] != want) {
            fail("the RAM's word at 0x%03x is 0x%08x, not 0x%08x", i * 4, ram[i], want);
        }
    }
}

/* A file that is no raw image, and one that is missing. */
static void test_refusals(const char* dir) {
    char path[1024];
    FILE* out;

    snprintf(path, sizeof(path), "%s/loader_short.bin", dir);
    out = fopen(path, "wb");
    if (out != NULL) {
        fputs("no disc", out);
        fclose(out);
    }
    if (port_disc_open(path) == 0) {
        fail("%s, of 7 bytes, opens as a disc", path);
    }
    remove(path);
    snprintf(path, sizeof(path), "%s/loader_missing.bin", dir);
    if (port_loader_start(path, NULL) == 0) {
        fail("the loader starts from %s, which is missing", path);
    }
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        fprintf(stderr, "usage: fft_loader_test DIR [BIN]\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!port_memory_init()) {
        return 1;
    }
    test_sha256();
    test_refusals(argv[1]);
    test_synthetic(argv[1]);
    if (argc == 3) {
        test_original(argv[2], 0);
        test_original(argv[2], 1);
        test_switches(argv[2]);
        test_read_under_way(argv[2]);
        test_altered(argv[1], argv[2]);
    }
    test_bios_words();
    if (failures != 0) {
        fprintf(stderr, "loader test: %d failures\n", failures);
        return 1;
    }
    printf("loader test: passed\n");
    return 0;
}
