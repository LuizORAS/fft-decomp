#ifndef PORT_LOADER_H
#define PORT_LOADER_H

/* The loader: reads the player's disc, loads MAIN into the PS1's RAM as the
 * BIOS does, with the Psy-Q start-up's work on memory, and gives each sector
 * of the disc with the port's changes: the native address in each data word
 * that holds a function's, and the data edits of the edition's options whose
 * switches are on (changes.h). It runs a disc that differs from the original,
 * and says what differs. */

#include <stdint.h>
#include <stdio.h>

#include "disc.h"

/* What the loader found on the disc. */
typedef struct port_loader_summary {
    int files_missing; /* files of the original disc it lacks */
    int files_added;   /* files the original disc lacks */
    int files_moved;
    int files_resized;
    int modules_differing; /* modules whose file differs from the original's */
    int functions_differing;
    int rodata_differing;
    int words_native;       /* function words that hold the port's function */
    int words_without_body; /* function words whose function has no body in the port yet: they stay */
    int words_unknown;      /* function words that name no function: they stay */
    int words_followed;     /* function words that name another function than the original's */
    int edits_ready;        /* data edits their switch applies: the disc holds the bytes that each edit of the
                             * switch in the same file replaces */
    int edits_skipped;      /* the others */
} port_loader_summary_t;

/* The native address of the function of a row of the loader's table, or 0
 * while the port has no body for it. */
uint32_t port_loader_native(int row);

/* Opens the disc at bin and loads MAIN. */
int port_loader_start(const char* bin, FILE* report);
/* Writes the words Sony's BIOS leaves at the RAM's start, which the game reads through null pointers. */
void port_loader_set_bios_words(void);
const port_loader_summary_t* port_loader_summary(void);
/* A sector of the disc with the port's changes. A read of a file, its sectors in order, has the data
 * edits whose switches were on when it began; a switch turned since counts from the next read. */
int port_loader_sector(uint32_t lba, uint8_t raw[PORT_DISC_RAW_BYTES]);
int port_loader_read(uint32_t lba, uint32_t count, void* dest);

#endif
