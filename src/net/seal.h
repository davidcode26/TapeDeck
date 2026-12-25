#pragma once
/*
 * What the devices of a group say to each other, sealed: nobody without the group's key can read it, change it, or send it again
 * (docs/SYNC.md, 5). ChaCha20-Poly1305 as in RFC 8439, and HChaCha20 to make keys of keys. No tables that depend on a secret, no
 * memory of its own. Portable C.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEAL_KEY  32
#define SEAL_MORE 16                         /* a sealed piece is that much longer */

/* A key out of another one and 16 bytes that needn't be secret */
void seal_derive(uint8_t out[SEAL_KEY], const uint8_t key[SEAL_KEY], const uint8_t with[16]);
/* In place: buf has n bytes and room for SEAL_MORE after them. no: never the same twice with one key */
void seal(const uint8_t key[SEAL_KEY], uint64_t no, const void *also, size_t also_n, uint8_t *buf, size_t n);
/* n: with SEAL_MORE. false: it isn't from the group, or was changed; buf is as it was */
bool seal_open(const uint8_t key[SEAL_KEY], uint64_t no, const void *also, size_t also_n, uint8_t *buf, size_t n);

/* For the tests: a nonce of 12 bytes as in the RFC */
void seal_12(const uint8_t key[SEAL_KEY], const uint8_t nonce[12], const void *also, size_t also_n, uint8_t *buf, size_t n);
