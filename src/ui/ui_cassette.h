#pragma once
/* The cassette (460 x 290), drawn like the "Cassette" component on the design canvas. */
#include "lib/stripes.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_CASSETTE_W 460
#define UI_CASSETTE_H 290

lv_obj_t *ui_cassette_create(lv_obj_t *parent);
void      ui_cassette_set_label(lv_obj_t *cassette, const char *title, const char *subtitle);
void      ui_cassette_set_side(lv_obj_t *cassette, char side);
void      ui_cassette_set_radio(lv_obj_t *cassette, bool on);         /* a station plays: the sender in place of the side */
void      ui_cassette_set_heard(lv_obj_t *cassette, bool on);         /* a microphone in place of the side */
void      ui_cassette_set_footer(lv_obj_t *cassette, const char *footer);
void      ui_cassette_set_type(lv_obj_t *cassette, const char *type);   /* "TYPE I" / "TYPE II" */
void      ui_cassette_set_left(lv_obj_t *cassette, const char *left);    /* on the shell, below the label: how much tape there is */
/* A small cover, 80 pixels at most either way; copied. NULL = "art goes here". */
void      ui_cassette_set_art(lv_obj_t *cassette, const uint16_t *rgb565, int w, int h);
lv_obj_t *ui_cassette_photo(lv_obj_t *cassette);                          /* its place, to tap on, also without one */
void      ui_cassette_set_stripes(lv_obj_t *cassette, const stripes_t *s);   /* NULL: red over orange */
void      ui_cassette_set_spinning(lv_obj_t *cassette, int speed);   /* 0: still, 1: plays, more: winds, less than 0: back */
/* 0.0 = all tape on the left reel, 1.0 = all on the right */
void      ui_cassette_set_progress(lv_obj_t *cassette, float progress);
