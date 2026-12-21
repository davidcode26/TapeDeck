#pragma once
/* The cassette (460 x 290), drawn like the "Cassette" component on the design canvas. */
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_CASSETTE_W 460
#define UI_CASSETTE_H 290

lv_obj_t *ui_cassette_create(lv_obj_t *parent);
void      ui_cassette_set_label(lv_obj_t *cassette, const char *title, const char *subtitle);
void      ui_cassette_set_side(lv_obj_t *cassette, char side);
void      ui_cassette_set_footer(lv_obj_t *cassette, const char *footer);
void      ui_cassette_set_type(lv_obj_t *cassette, const char *type);   /* "TYPE I" / "TYPE II" */
/* JPEG bytes (e.g. the 200x200 AVRCP thumbnail). Takes ownership; NULL = "art goes here". */
void      ui_cassette_set_art(lv_obj_t *cassette, uint8_t *jpeg, size_t len);
void      ui_cassette_set_spinning(lv_obj_t *cassette, bool spinning, bool fast);
/* 0.0 = all tape on the left reel, 1.0 = all on the right */
void      ui_cassette_set_progress(lv_obj_t *cassette, float progress);
