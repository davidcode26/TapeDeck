#pragma once
/*
 * The model for songparts_describe, run by Core ML: on a Mac, an iPhone or an iPad (macOS 15, iOS 18). Compile apple/coreml.m with it, as Objective-C
 * with ARC, and link CoreML and Foundation.
 *
 * It takes two files. The model, compiled (.mlmodelc): tools/make_model.py makes it from LAION's CLAP. And model/ear.bin: the mean vector of many songs
 * and the 256 directions that a record keeps, as 32-bit floats; records are only alike if they were made with the same one.
 * It runs on the Neural Engine or the processor, not on the graphics chip: an iPhone doesn't let an app use that while another one is on the screen.
 */
#include <stddef.h>

#include "songparts/record.h"

/* One at a time. version: for the records, songparts_model_t's. Takes some seconds the first time. NULL: it can't be had, and `why` says so if it isn't
 * NULL. What it returns stays until songparts_coreml_close; its hear may be called from several threads at once */
const songparts_model_t *songparts_coreml_open(const char *model, const char *ear, uint16_t version, char *why, size_t cap);
void songparts_coreml_close(void);                           /* gives its memory back; when nobody hears any more */
