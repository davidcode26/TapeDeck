#pragma once
/* Searching the library as one types, over its screen: artists, albums and songs. Call under the display lock. */
#include "lib/search.h"
#include "lvgl.h"

typedef struct {
    void (*open)(search_kind_t kind, const uint32_t *ids, uint32_t n, uint32_t first);      /* tapped: its songs; for a song all that were found, and which */
    int  (*mixed)(const uint32_t *ids, uint32_t n);                                          /* on the mix: 0 none of them, 1 some, 2 all */
    void (*mix)(const uint32_t *ids, uint32_t n);                                            /* put them on it, or take them off */
} search_does_t;
void ui_search_open(lv_obj_t *screen, const search_does_t *does, uint32_t playing);          /* with the words of the last time */
void ui_search_close(void);
void ui_search_playing(uint32_t id);
