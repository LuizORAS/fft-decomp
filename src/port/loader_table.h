#ifndef PORT_LOADER_TABLE_H
#define PORT_LOADER_TABLE_H

/* What the loader knows of the original disc, which make build EDITION=port
 * writes from target/ to build/<edition>/loader_table.c: where each file and
 * function lies and the hashes of their bytes, never the bytes. A hash of 8
 * bytes is the first 8 of the bytes' SHA-256, target/'s 16 hex digits. */

#include <stdint.h>

/* A module: a file the game loads at a fixed address, with its function rows
 * and the data words in it that hold a function's address. */
typedef struct port_loader_module {
    const char* id;
    const char* file; /* its path on the disc */
    uint32_t load;    /* the address of the file's first byte */
    uint32_t size;
    uint8_t sha256[32];
    int first_row;
    int rows;
    int first_word;
    int words;
} port_loader_module_t;

/* A function row of target/, in target/'s order (modules, then addresses):
 * its index is the row port_loader_native takes. */
typedef struct port_loader_row {
    const char* name;
    int module;
    uint32_t addr;
    uint32_t size;
    uint8_t hash[8];
    int first_rodata;
    int rodata;
} port_loader_row_t;

/* A function's .rodata. */
typedef struct port_loader_rodata {
    uint32_t addr;
    uint32_t size;
    uint8_t hash[8];
} port_loader_rodata_t;

/* A data word of a module that holds a function's address: on the original
 * disc, row's. */
typedef struct port_loader_word {
    uint32_t addr;
    int row;
} port_loader_word_t;

/* A data edit of the edition's options: length bytes at offset in a file of
 * the disc (a module's file, or another), and the hash of the original bytes
 * they replace. */
typedef struct port_loader_edit {
    const char* file;
    uint32_t offset;
    uint32_t length;
    const uint8_t* bytes;
    uint8_t hash[8];
    const char* option;
    const char* where; /* as target/edits.yaml places it */
    int switch_index;  /* the switch that applies it, in port_switches (changes.h) */
} port_loader_edit_t;

/* A file of the original disc: its first sector and the size its record
 * gives (a mixed file's, an STR movie or XA audio, counts 2048 bytes a
 * sector). */
typedef struct port_loader_file {
    const char* path;
    uint32_t lba;
    uint32_t size;
} port_loader_file_t;

/* The places of the Psy-Q start-up's work on MAIN: the area it clears, the
 * words that give the RAM's and the stack's sizes, and those it writes the
 * heap's start and size to. */
typedef struct port_loader_crt {
    uint32_t bss_start;
    uint32_t bss_end;
    uint32_t ram_size;
    uint32_t stack_size;
    uint32_t heap_base;
    uint32_t heap_size;
} port_loader_crt_t;

extern const port_loader_module_t port_loader_modules[];
extern const int port_loader_module_count;
extern const int port_loader_main; /* MAIN's module */
extern const port_loader_row_t port_loader_rows[];
extern const int port_loader_row_count;
extern const port_loader_rodata_t port_loader_rodata[];
extern const port_loader_word_t port_loader_words[];
extern const int port_loader_word_count;
extern const port_loader_edit_t port_loader_edits[];
extern const int port_loader_edit_count;
extern const char port_loader_options[]; /* the options whose edits the table holds */
extern const port_loader_file_t port_loader_files[];
extern const int port_loader_file_count;
extern const port_loader_crt_t port_loader_crt;

#endif
