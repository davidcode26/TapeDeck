#pragma once
/*
 * Several files as one zip that is sent while it is made. Music is packed already, so it goes in as it is ("stored"): that costs a
 * checksum and no memory. What the zip's end says of each file is worked out first, but for the checksums, so its size is known before
 * the first byte. Over 4 GB, too (zip64); a single file of 4 GB or more is left out.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct zip_out zip_out_t;

/* path: that of file i, into out (cap); false or "": there is none. In the zip they are named from the folder on that all are in.
 * NULL: no memory, or none of the files is there */
zip_out_t *zip_plan(uint32_t n, bool (*path)(void *ctx, uint32_t i, char *out, size_t cap), void *ctx);
uint32_t   zip_files(const zip_out_t *z);
uint64_t   zip_size(const zip_out_t *z);
/* All of it, in pieces of at most cap, which buf holds. put: false ends it. false: it was ended, or a file isn't any more what it was: what
 * was sent is no whole zip then */
bool       zip_send(zip_out_t *z, void *buf, size_t cap, bool (*put)(void *ctx, const void *data, size_t n), void *ctx);
void       zip_free(zip_out_t *z);
