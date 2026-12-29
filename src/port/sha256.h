#ifndef PORT_SHA256_H
#define PORT_SHA256_H

/* SHA-256 (FIPS 180-4), with which the loader checks the player's disc
 * against the hashes target/ holds. */

#include <stddef.h>
#include <stdint.h>

typedef struct port_sha256 {
    uint32_t state[8];
    uint64_t length; /* bytes hashed so far */
    uint8_t block[64];
    uint32_t used; /* bytes in block */
} port_sha256_t;

void port_sha256_init(port_sha256_t* sha);
void port_sha256_update(port_sha256_t* sha, const void* data, size_t length);
void port_sha256_final(port_sha256_t* sha, uint8_t digest[32]);
void port_sha256(const void* data, size_t length, uint8_t digest[32]);

#endif
