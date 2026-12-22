#pragma once
/*
 * Names and places to pick from when labelling: what was used last comes first, then a few ready-made ones.
 * Kept as text on the card, one to a line ("name Rehearsal", "place Kitchen"), so they can be edited on a computer.
 * Portable C; any task.
 */
#include <stdint.h>

#define LABEL_MAX   40          /* bytes with the 0 */
#define LABEL_PICKS 8

typedef enum { LABEL_NAME, LABEL_PLACE } label_kind_t;
typedef struct { char text[LABEL_MAX]; } label_t;

void     labels_init(const char *path);
void     labels_used(label_kind_t kind, const char *text);      /* to the front; writes the file. "" does nothing */
uint32_t labels_list(label_kind_t kind, label_t out[LABEL_PICKS]);
