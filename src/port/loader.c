/* The loader (loader.h). At the start it checks the player's disc against
 * the table make build EDITION=port writes from target/ (loader_table.h),
 * plans the port's changes to the disc's sectors, says what differs from the
 * original and loads MAIN; each sector read afterwards comes with the
 * changes, so a read gets them wherever it puts the bytes. MAIN's text loads
 * at its original address, in the PS1's RAM, which port_memory_init maps
 * first. */
#include "loader.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "changes.h"
#include "loader_table.h"
#include "sha256.h"

/* MAIN's PS-X EXE header, before its text: its magic, where its text loads
 * and the area the BIOS clears. */
#define EXE_HEADER_BYTES 0x800
#define EXE_TEXT_ADDR    0x18
#define EXE_TEXT_SIZE    0x1c
#define EXE_BSS_ADDR     0x28
#define EXE_BSS_SIZE     0x2c

/* The PS1's RAM, at the address the game uses (the cached segment), and the
 * bits the Psy-Q start-up strips to make one physical. */
#define RAM_START    0x80000000u
#define RAM_END      0x80200000u
#define SEGMENT_BITS 3

/* A change to the player's disc: length bytes of the pool at offset in the
 * user data of sector lba, always there or, for a data edit, while the edit
 * is on. */
#define ALWAYS (-1)
typedef struct patch {
    uint32_t lba;
    uint32_t offset;
    uint32_t length;
    uint32_t bytes;
    int edit; /* in port_loader_edits, or ALWAYS */
} patch_t;

/* A file the data edits change: where it lies and the sector the read under
 * way takes next. */
typedef struct edited_file {
    uint32_t lba;
    uint32_t sectors;
    uint32_t next;
} edited_file_t;

static patch_t* patches;
static int patch_count;
static int patch_room;
static uint8_t* pool;
static uint32_t pool_used;
static uint32_t pool_room;
static edited_file_t* edited_files;
static int edited_file_count;
static int* edit_files; /* each edit's file in edited_files, or -1 when it is not applied */
static int* edit_on;    /* whether the read under way of its file has it */
static port_loader_summary_t summary;
static FILE* report;
static const char* disc_path;

/* A line of the report. */
static void note(const char* format, ...) {
    va_list args;

    if (report == NULL) {
        return;
    }
    va_start(args, format);
    fputs("port: ", report);
    vfprintf(report, format, args);
    fputc('\n', report);
    va_end(args);
}

/* Why the loader stops. */
static int stop(const char* format, ...) {
    va_list args;

    va_start(args, format);
    fprintf(stderr, "port: %s: ", disc_path);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
    return -1;
}

static uint32_t le32(const uint8_t* bytes) {
    return bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static uint32_t* ram_word(uint32_t addr) {
    return (uint32_t*)(uintptr_t)addr;
}

/* Adds the change of length bytes at offset in the file whose first sector
 * is lba, split at the sectors' ends. */
static int add_patch(uint32_t lba, uint32_t offset, const uint8_t* bytes, uint32_t length, int edit) {
    while (length > 0) {
        uint32_t in_sector = offset % PORT_DISC_DATA_BYTES;
        uint32_t take = PORT_DISC_DATA_BYTES - in_sector;

        if (take > length) {
            take = length;
        }
        if (patch_count == patch_room) {
            int room = patch_room ? patch_room * 2 : 2048;
            patch_t* grown = realloc(patches, (size_t)room * sizeof(*patches));
            if (grown == NULL) {
                return stop("out of memory");
            }
            patches = grown;
            patch_room = room;
        }
        if (pool_used + take > pool_room) {
            uint32_t room = pool_room ? pool_room * 2 : 16384;
            uint8_t* grown;
            while (room < pool_used + take) {
                room *= 2;
            }
            grown = realloc(pool, room);
            if (grown == NULL) {
                return stop("out of memory");
            }
            pool = grown;
            pool_room = room;
        }
        memcpy(pool + pool_used, bytes, take);
        patches[patch_count].lba = lba + offset / PORT_DISC_DATA_BYTES;
        patches[patch_count].offset = in_sector;
        patches[patch_count].length = take;
        patches[patch_count].bytes = pool_used;
        patches[patch_count].edit = edit;
        patch_count++;
        pool_used += take;
        bytes += take;
        offset += take;
        length -= take;
    }
    return 0;
}

static int compare_patches(const void* a, const void* b) {
    const patch_t* left = a;
    const patch_t* right = b;

    if (left->lba != right->lba) {
        return left->lba < right->lba ? -1 : 1;
    }
    return left->offset < right->offset ? -1 : left->offset > right->offset;
}

/* A read of sector lba: when it begins a read of a file the edits change (its
 * first sector, or one that does not follow the last), each edit of the file
 * takes its switch's state. The rest of the read keeps it, so a compressed
 * text, whose edits lie in several sectors, never comes with some of them. */
static void follow_switches(uint32_t lba) {
    int file, edit;

    for (file = 0; file < edited_file_count; file++) {
        edited_file_t* f = &edited_files[file];
        if (lba < f->lba || lba - f->lba >= f->sectors) {
            continue;
        }
        for (edit = 0; (lba == f->lba || lba != f->next) && edit < port_loader_edit_count; edit++) {
            if (edit_files[edit] == file) {
                edit_on[edit] = port_switch_on[port_loader_edits[edit].switch_index];
            }
        }
        f->next = lba + 1;
    }
}

int port_loader_sector(uint32_t lba, uint8_t raw[PORT_DISC_RAW_BYTES]) {
    int low = 0;
    int high = patch_count;

    if (port_disc_read_raw(lba, raw) != 0) {
        return -1;
    }
    follow_switches(lba);
    while (low < high) {
        int middle = low + (high - low) / 2;
        if (patches[middle].lba < lba) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    for (; low < patch_count && patches[low].lba == lba; low++) {
        if (patches[low].edit == ALWAYS || edit_on[patches[low].edit]) {
            memcpy(raw + PORT_DISC_DATA_OFFSET + patches[low].offset, pool + patches[low].bytes, patches[low].length);
        }
    }
    return 0;
}

/* The user data of count Form 1 sectors from lba, with the port's changes. */
int port_loader_read(uint32_t lba, uint32_t count, void* dest) {
    uint8_t raw[PORT_DISC_RAW_BYTES];
    uint8_t* out = dest;
    uint32_t index;

    for (index = 0; index < count; index++) {
        if (port_loader_sector(lba + index, raw) != 0) {
            return -1;
        }
        memcpy(out + index * PORT_DISC_DATA_BYTES, raw + PORT_DISC_DATA_OFFSET, PORT_DISC_DATA_BYTES);
    }
    return 0;
}

static uint32_t file_sectors(const port_disc_file_t* file) {
    return (file->size + PORT_DISC_DATA_BYTES - 1) / PORT_DISC_DATA_BYTES;
}

/* A file's bytes as the player's disc holds them, in whole sectors. */
static uint8_t* read_file(const port_disc_file_t* file) {
    uint8_t* bytes = malloc((size_t)(file_sectors(file) ? file_sectors(file) : 1) * PORT_DISC_DATA_BYTES);

    if (bytes == NULL) {
        stop("out of memory");
        return NULL;
    }
    if (port_disc_read(file->lba, file_sectors(file), bytes) != 0) {
        stop("%s runs past the disc's end", file->path);
        free(bytes);
        return NULL;
    }
    return bytes;
}

/* Reads length bytes at offset in a file as the player's disc holds them. */
static int read_range(const port_disc_file_t* file, uint32_t offset, uint32_t length, uint8_t* dest) {
    uint8_t sector[PORT_DISC_DATA_BYTES];

    while (length > 0) {
        uint32_t in_sector = offset % PORT_DISC_DATA_BYTES;
        uint32_t take = PORT_DISC_DATA_BYTES - in_sector;

        if (take > length) {
            take = length;
        }
        if (port_disc_read(file->lba + offset / PORT_DISC_DATA_BYTES, 1, sector) != 0) {
            return stop("%s runs past the disc's end", file->path);
        }
        memcpy(dest, sector + in_sector, take);
        dest += take;
        offset += take;
        length -= take;
    }
    return 0;
}

/* Whether length bytes at offset in a file of size bytes have hash. */
static int hash_matches(const uint8_t* bytes, uint32_t size, uint32_t offset, uint32_t length, const uint8_t hash[8]) {
    uint8_t digest[32];

    if (offset > size || length > size - offset) {
        return 0;
    }
    port_sha256(bytes + offset, length, digest);
    return memcmp(digest, hash, 8) == 0;
}

static const port_disc_file_t* find_file(const char* path) {
    const port_disc_file_t* file = port_disc_find(path);
    return file != NULL && !file->directory ? file : NULL;
}

static int compare_table_paths(const void* a, const void* b) {
    return strcmp((*(const port_loader_file_t* const*)a)->path, (*(const port_loader_file_t* const*)b)->path);
}

/* Says which files of the original disc the player's lacks, has moved or
 * has resized, and which it adds. */
static int check_files(void) {
    const port_loader_file_t** sorted = malloc((size_t)port_loader_file_count * sizeof(*sorted));
    int index;

    if (sorted == NULL) {
        return stop("out of memory");
    }
    for (index = 0; index < port_loader_file_count; index++) {
        const port_loader_file_t* original = &port_loader_files[index];
        const port_disc_file_t* file = find_file(original->path);

        sorted[index] = original;
        if (file == NULL) {
            summary.files_missing++;
            note("%s: missing", original->path);
            continue;
        }
        if (file->lba != original->lba) {
            summary.files_moved++;
            note("%s: at sector %u, the original's at %u", original->path, file->lba, original->lba);
        }
        if (file->size != original->size) {
            summary.files_resized++;
            note("%s: %u bytes, the original's %u", original->path, file->size, original->size);
        }
    }
    qsort(sorted, (size_t)port_loader_file_count, sizeof(*sorted), compare_table_paths);
    for (index = 0; index < port_disc_file_count(); index++) {
        const port_disc_file_t* file = port_disc_file(index);
        port_loader_file_t key;
        const port_loader_file_t* pointer = &key;

        key.path = file->path;
        if (!file->directory
            && bsearch(&pointer, sorted, (size_t)port_loader_file_count, sizeof(*sorted), compare_table_paths)
                == NULL) {
            summary.files_added++;
            note("%s: not on the original disc", file->path);
        }
    }
    free(sorted);
    return 0;
}

/* The row of module's function that starts at addr, or -1. */
static int find_row(int module, uint32_t addr) {
    const port_loader_module_t* m = &port_loader_modules[module];
    int low = m->first_row;
    int high = m->first_row + m->rows;

    while (low < high) {
        int middle = low + (high - low) / 2;
        if (port_loader_rows[middle].addr < addr) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < m->first_row + m->rows && port_loader_rows[low].addr == addr ? low : -1;
}

/* Says which functions of a module that differs from the original have
 * other bytes, code or .rodata. The port runs its own code, never the
 * disc's: the PS1's RAM is not executable. */
static void compare_rows(const port_loader_module_t* m, const uint8_t* bytes, uint32_t size) {
    int index;

    for (index = m->first_row; index < m->first_row + m->rows; index++) {
        const port_loader_row_t* row = &port_loader_rows[index];
        int rodata;

        if (!hash_matches(bytes, size, row->addr - m->load, row->size, row->hash)) {
            summary.functions_differing++;
            note("%s: the code of %s differs; the port does not run the disc's code", m->file, row->name);
        }
        for (rodata = row->first_rodata; rodata < row->first_rodata + row->rodata; rodata++) {
            const port_loader_rodata_t* data = &port_loader_rodata[rodata];
            if (!hash_matches(bytes, size, data->addr - m->load, data->size, data->hash)) {
                summary.rodata_differing++;
                note("%s: the .rodata of %s at 0x%08x differs", m->file, row->name, data->addr);
            }
        }
    }
}

/* Plans the native address in each of a module's words that holds a
 * function's: the function the original names when the word holds its
 * address, the one it holds when another function of that module starts
 * there, and none (the word stays) when no function does. */
static int plan_words(const port_loader_module_t* m, const port_disc_file_t* file, const uint8_t* bytes) {
    int index;

    for (index = m->first_word; index < m->first_word + m->words; index++) {
        const port_loader_word_t* word = &port_loader_words[index];
        const port_loader_row_t* named = &port_loader_rows[word->row];
        uint32_t offset = word->addr - m->load;
        uint32_t value;
        uint32_t native;
        uint8_t out[4];
        int row;

        if (offset > file->size || file->size - offset < 4) {
            summary.words_unknown++;
            note("%s: the word at 0x%08x, which holds %s's address, lies past the file's end", m->file, word->addr,
                named->name);
            continue;
        }
        value = le32(bytes + offset);
        row = value == named->addr ? word->row : find_row(named->module, value);
        if (row < 0) {
            summary.words_unknown++;
            note("%s: the word at 0x%08x holds 0x%08x in place of %s's address, and no function of %s starts "
                 "there; it stays",
                m->file, word->addr, value, named->name, port_loader_modules[named->module].id);
            continue;
        }
        if (row != word->row) {
            summary.words_followed++;
            note("%s: the word at 0x%08x names %s in place of %s; it holds the port's %s", m->file, word->addr,
                port_loader_rows[row].name, named->name, port_loader_rows[row].name);
        }
        native = port_loader_native(row);
        if (native == 0) {
            summary.words_without_body++;
            continue;
        }
        summary.words_native++;
        out[0] = (uint8_t)native;
        out[1] = (uint8_t)(native >> 8);
        out[2] = (uint8_t)(native >> 16);
        out[3] = (uint8_t)(native >> 24);
        if (add_patch(file->lba, offset, out, sizeof(out), ALWAYS) != 0) {
            return -1;
        }
    }
    return 0;
}

/* Checks a module's file against the original's, and plans its words. */
static int plan_module(int module) {
    const port_loader_module_t* m = &port_loader_modules[module];
    const port_disc_file_t* file = find_file(m->file);
    uint8_t digest[32];
    uint8_t* bytes;
    int result;

    if (file == NULL) {
        return 0; /* check_files said it is missing */
    }
    bytes = read_file(file);
    if (bytes == NULL) {
        return -1;
    }
    port_sha256(bytes, file->size, digest);
    if (memcmp(digest, m->sha256, sizeof(digest)) != 0) {
        summary.modules_differing++;
        note("%s: differs from the original's (module %s)", m->file, m->id);
        compare_rows(m, bytes, file->size);
    }
    result = plan_words(m, file, bytes);
    free(bytes);
    return result;
}

/* The place in edited_files of a file an edit changes, added when it is not there yet. */
static int edited_file(const port_disc_file_t* file) {
    int index;

    for (index = 0; index < edited_file_count; index++) {
        if (edited_files[index].lba == file->lba) {
            return index;
        }
    }
    edited_files[index].lba = edited_files[index].next = file->lba;
    edited_files[index].sectors = file_sectors(file);
    edited_file_count++;
    return index;
}

/* Whether an edit's file holds the original bytes it replaces: *refusal is
 * NULL when it does, or why the edit cannot apply. */
static int check_edit(const port_loader_edit_t* edit, const char** refusal) {
    const port_disc_file_t* file = find_file(edit->file);
    uint8_t digest[32];
    uint8_t* original;

    *refusal = NULL;
    if (file == NULL) {
        *refusal = "the file is missing";
        return 0;
    }
    if (edit->offset > file->size || file->size - edit->offset < edit->length) {
        *refusal = "it runs past the file's end";
        return 0;
    }
    original = malloc(edit->length);
    if (original == NULL) {
        return stop("out of memory");
    }
    if (read_range(file, edit->offset, edit->length, original) != 0) {
        free(original);
        return -1;
    }
    port_sha256(original, edit->length, digest);
    if (memcmp(digest, edit->hash, sizeof(edit->hash)) != 0) {
        *refusal = memcmp(original, edit->bytes, edit->length) == 0
            ? "the disc already holds its bytes"
            : "the bytes it replaces differ from the original's";
    }
    free(original);
    return 0;
}

/* The first refused edit of the switch and the file of edit, or -1. */
static int refused_with(const port_loader_edit_t* edit, const char* const* refusals) {
    int index;

    for (index = 0; index < port_loader_edit_count; index++) {
        const port_loader_edit_t* other = &port_loader_edits[index];
        if (refusals[index] != NULL && other->switch_index == edit->switch_index
            && strcmp(other->file, edit->file) == 0) {
            return index;
        }
    }
    return -1;
}

/* Plans the data edits, for their switches to apply. The edits of a switch
 * in one file apply all or none, since one can depend on another (a later
 * back-reference of a compressed text on the text it copies): each one's
 * original bytes must be there. */
static int plan_edits(void) {
    const char** refusals = calloc((size_t)port_loader_edit_count + 1, sizeof(*refusals));
    int index;

    edited_files = calloc((size_t)port_loader_edit_count + 1, sizeof(*edited_files));
    edit_files = calloc((size_t)port_loader_edit_count + 1, sizeof(*edit_files));
    edit_on = calloc((size_t)port_loader_edit_count + 1, sizeof(*edit_on));
    if (refusals == NULL || edited_files == NULL || edit_files == NULL || edit_on == NULL) {
        free(refusals);
        return stop("out of memory");
    }
    for (index = 0; index < port_loader_edit_count; index++) {
        if (check_edit(&port_loader_edits[index], &refusals[index]) != 0) {
            free(refusals);
            return -1;
        }
    }
    for (index = 0; index < port_loader_edit_count; index++) {
        const port_loader_edit_t* edit = &port_loader_edits[index];
        int refused = refused_with(edit, refusals);

        edit_files[index] = -1;
        if (refused < 0) {
            const port_disc_file_t* file = find_file(edit->file);
            summary.edits_ready++;
            edit_files[index] = edited_file(file);
            if (add_patch(file->lba, edit->offset, edit->bytes, edit->length, index) != 0) {
                free(refusals);
                return -1;
            }
            continue;
        }
        summary.edits_skipped++;
        if (refusals[index] != NULL) {
            note("%s: the edit of %s at %s is not applied: %s", edit->file, edit->option, edit->where, refusals[index]);
        } else {
            note("%s: the edit of %s at %s is not applied: the one at %s is not, and %s applies its edits of a file "
                 "together",
                edit->file, edit->option, edit->where, port_loader_edits[refused].where,
                port_switches[edit->switch_index].name);
        }
    }
    free(refusals);
    return 0;
}

/* Loads MAIN as the BIOS does (its text at its address, its BSS cleared),
 * then does the Psy-Q start-up's work on memory: it clears the area from
 * its saved return address to the BSS's end and gives the heap the RAM from
 * there to the stack. */
static int load_main(void) {
    const port_loader_module_t* m = &port_loader_modules[port_loader_main];
    const port_loader_crt_t* crt = &port_loader_crt;
    const port_disc_file_t* file = find_file(m->file);
    uint32_t text_addr;
    uint32_t text_size;
    uint32_t bss_addr;
    uint32_t bss_size;
    uint32_t ram_top;
    uint32_t heap_address;
    uint8_t* exe;

    if (file == NULL) {
        return stop("MAIN's file %s is missing", m->file);
    }
    if (file->size < EXE_HEADER_BYTES) {
        return stop("%s is no PS-X EXE", m->file);
    }
    exe = malloc((size_t)file_sectors(file) * PORT_DISC_DATA_BYTES);
    if (exe == NULL) {
        return stop("out of memory");
    }
    if (port_loader_read(file->lba, file_sectors(file), exe) != 0) {
        free(exe);
        return stop("%s runs past the disc's end", m->file);
    }
    text_addr = le32(exe + EXE_TEXT_ADDR);
    text_size = le32(exe + EXE_TEXT_SIZE);
    bss_addr = le32(exe + EXE_BSS_ADDR);
    bss_size = le32(exe + EXE_BSS_SIZE);
    if (memcmp(exe, "PS-X EXE", 8) != 0) {
        free(exe);
        return stop("%s is no PS-X EXE", m->file);
    }
    if (text_addr != m->load + EXE_HEADER_BYTES) {
        free(exe);
        return stop("%s loads at 0x%08x, the original at 0x%08x: the port runs MAIN's C at the original's addresses",
            m->file, text_addr, m->load + EXE_HEADER_BYTES);
    }
    if (text_size > file->size - EXE_HEADER_BYTES || text_size > RAM_END - text_addr
        || (bss_size != 0 && (bss_addr < RAM_START || bss_addr >= RAM_END || bss_size > RAM_END - bss_addr))) {
        free(exe);
        return stop("%s's text or BSS lies past the file or the RAM", m->file);
    }
    memcpy(ram_word(text_addr), exe + EXE_HEADER_BYTES, text_size);
    free(exe);
    if (bss_size != 0) {
        memset(ram_word(bss_addr), 0, bss_size);
    }
    memset(ram_word(crt->bss_start), 0, crt->bss_end - crt->bss_start);
    ram_top = *ram_word(crt->ram_size) - 8;
    heap_address = (crt->bss_end << SEGMENT_BITS) >> SEGMENT_BITS;
    *ram_word(crt->heap_size) = ram_top - *ram_word(crt->stack_size) - heap_address;
    *ram_word(crt->heap_base) = heap_address | RAM_START;
    return 0;
}

/* What Sony's BIOS leaves in the words the game reads through null pointers
 * (psx-spx, "BIOS RAM Map" and "Garbage Area at Address 00000000h"; an older BIOS
 * has 0x275A0C50 at 4). The rest of the kernel's area, its vectors, tables
 * and code, stays 0 in the port. */
void port_loader_set_bios_words(void) {
    static const struct {
        uint32_t addr, word;
    } words[] = {
        { RAM_START, 0x00000003u },
        { RAM_START + 0x04, 0x275A0C80u },
        { RAM_START + 0x08, 0x03400008u },
        { RAM_START + 0x60, 2 },    /* the RAM's size in MiB */
        { RAM_START + 0x68, 0xFF }, /* unknown */
    };
    int i;

    for (i = 0; i < (int)(sizeof(words) / sizeof(words[0])); i++) {
        *ram_word(words[i].addr) = words[i].word;
    }
}

/* Opens the player's disc at bin, says on report what differs from the
 * original (nothing when report is NULL), plans the port's changes and loads
 * MAIN; says on stderr why it cannot. */
int port_loader_start(const char* bin, FILE* out) {
    int different;
    int off = 0;
    int index;

    free(patches);
    free(pool);
    free(edited_files);
    free(edit_files);
    free(edit_on);
    patches = NULL;
    pool = NULL;
    edited_files = NULL;
    edit_files = edit_on = NULL;
    edited_file_count = 0;
    patch_count = patch_room = 0;
    pool_used = pool_room = 0;
    memset(&summary, 0, sizeof(summary));
    report = out;
    disc_path = bin;
    if (port_disc_open(bin) != 0) {
        return -1;
    }
    if (check_files() != 0) {
        return -1;
    }
    for (index = 0; index < port_loader_module_count; index++) {
        if (plan_module(index) != 0) {
            return -1;
        }
    }
    if (plan_edits() != 0) {
        return -1;
    }
    qsort(patches, (size_t)patch_count, sizeof(*patches), compare_patches);
    different = summary.files_missing || summary.files_added || summary.files_moved || summary.files_resized
        || summary.modules_differing;
    if (different) {
        note("%s differs from the original disc as above: %d files missing, %d added, %d moved, %d resized, "
             "%d modules differ",
            bin, summary.files_missing, summary.files_added, summary.files_moved, summary.files_resized,
            summary.modules_differing);
    } else {
        note("%s is the original disc: %d files, %d modules", bin, port_loader_file_count, port_loader_module_count);
    }
    note("%d function words: %d hold the port's function, %d wait for a body, %d name no function; %d name "
         "another function than the original's",
        port_loader_word_count, summary.words_native, summary.words_without_body, summary.words_unknown,
        summary.words_followed);
    for (index = 0; index < port_loader_edit_count; index++) {
        off += edit_files[index] >= 0 && !port_switch_on[port_loader_edits[index].switch_index];
    }
    note("%d data edits of %s: %d on, %d off, %d skipped", port_loader_edit_count, port_loader_options,
        summary.edits_ready - off, off, summary.edits_skipped);
    return load_main();
}

const port_loader_summary_t* port_loader_summary(void) {
    return &summary;
}
