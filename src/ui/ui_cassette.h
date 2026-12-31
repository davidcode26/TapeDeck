#pragma once
/* The cassette (460 x 290), drawn like the "Cassette" component on the design canvas. */
#include "lib/stripes.h"
#include "lvgl.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_CASSETTE_W 460
#define UI_CASSETTE_H 290

#ifndef TD_NO_DECK
lv_obj_t *ui_cassette_create(lv_obj_t *parent);
#else
static inline lv_obj_t *ui_cassette_create(lv_obj_t *parent) { lv_obj_t *o = lv_obj_create(parent); lv_obj_remove_style_all(o); lv_obj_set_size(o, 0, 0); return o; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_label(lv_obj_t *cassette, const char *title, const char *subtitle);
#else
static inline void      ui_cassette_set_label(lv_obj_t *cassette, const char *title, const char *subtitle) { (void)cassette; (void)title; (void)subtitle; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_side(lv_obj_t *cassette, char side);
#else
static inline void      ui_cassette_set_side(lv_obj_t *cassette, char side) { (void)cassette; (void)side; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_radio(lv_obj_t *cassette, bool on);         /* a station plays: the sender in place of the side */
#else
static inline void      ui_cassette_set_radio(lv_obj_t *cassette, bool on) { (void)cassette; (void)on; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_heard(lv_obj_t *cassette, bool on);         /* a microphone in place of the side */
#else
static inline void      ui_cassette_set_heard(lv_obj_t *cassette, bool on) { (void)cassette; (void)on; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_footer(lv_obj_t *cassette, const char *footer);
#else
static inline void      ui_cassette_set_footer(lv_obj_t *cassette, const char *footer) { (void)cassette; (void)footer; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_type(lv_obj_t *cassette, const char *type);   /* "TYPE I" / "TYPE II" */
#else
static inline void      ui_cassette_set_type(lv_obj_t *cassette, const char *type) { (void)cassette; (void)type; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_left(lv_obj_t *cassette, const char *left);    /* on the shell, below the label: how much tape there is */
#else
static inline void      ui_cassette_set_left(lv_obj_t *cassette, const char *left) { (void)cassette; (void)left; }
#endif
/* A small cover, 80 pixels at most either way; copied. NULL = "art goes here". */
#ifndef TD_NO_DECK
void      ui_cassette_set_art(lv_obj_t *cassette, const uint16_t *rgb565, int w, int h);
#else
static inline void      ui_cassette_set_art(lv_obj_t *cassette, const uint16_t *rgb565, int w, int h) { (void)cassette; (void)rgb565; (void)w; (void)h; }
#endif
#ifndef TD_NO_DECK
lv_obj_t *ui_cassette_photo(lv_obj_t *cassette);                          /* its place, to tap on, also without one */
#else
static inline lv_obj_t *ui_cassette_photo(lv_obj_t *cassette) { return cassette; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_stripes(lv_obj_t *cassette, const stripes_t *s);   /* NULL: red over orange */
#else
static inline void      ui_cassette_set_stripes(lv_obj_t *cassette, const stripes_t *s) { (void)cassette; (void)s; }
#endif
#ifndef TD_NO_DECK
void      ui_cassette_set_spinning(lv_obj_t *cassette, int speed);   /* 0: still, 1: plays, more: winds, less than 0: back */
#else
static inline void      ui_cassette_set_spinning(lv_obj_t *cassette, int speed) { (void)cassette; (void)speed; }
#endif
/* 0.0 = all tape on the left reel, 1.0 = all on the right */
#ifndef TD_NO_DECK
void      ui_cassette_set_progress(lv_obj_t *cassette, float progress);
#else
static inline void      ui_cassette_set_progress(lv_obj_t *cassette, float progress) { (void)cassette; (void)progress; }
#endif
