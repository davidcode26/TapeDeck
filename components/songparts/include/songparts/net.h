#pragma once
/*
 * The model for songparts_describe where there is no Core ML: on Android, or any computer. Plain C, no other library. It knows this one model,
 * CLAP's audio half (a Swin transformer: 18 blocks in 4 stages), and runs it on the processor.
 *
 * It takes two files. The model: tools/make_net.py makes it from Ear8.mlpackage, with the same 8-bit weights, so that it says what Core ML says.
 * And model/ear.bin, as for songparts/coreml.h.
 */
#include <stddef.h>
#include <sys/types.h>

#include "songparts/record.h"

/* One at a time. The model stays in its file and is read from there as it is needed, 70 MB that the system can take back. version: for the records,
 * songparts_model_t's. NULL: it can't be had, and `why` says so if it isn't NULL. What it returns stays until songparts_net_close; its hear may be called from
 * several threads at once, and takes 5 MB each time */
const songparts_model_t *songparts_net_open(const char *model, const char *ear, uint16_t version, char *why, size_t cap);
/* The same with both files inside others, uncompressed, such as an Android app's package. The descriptors may be closed behind it */
const songparts_model_t *songparts_net_open_at(int model, off_t from, size_t size, int ear, off_t ear_from, size_t ear_size, uint16_t version, char *why, size_t cap);
void songparts_net_close(void);
/* What it calculates with, once it is open: "SME2", "16-bit NEON" or "32 bits" */
const char *songparts_net_uses(void);                              /* when nobody hears any more */
