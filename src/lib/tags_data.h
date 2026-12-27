#pragma once
/* For lib/tags.c only; made together with tags_data.c */
#include <stdint.h>

#define TAGS     216
#define TAG_RAWS 232
#define TAG_DIM  256
#define TAGS_VERSION 1                                       /* another one when any of it changes: the tables are made anew */

/* TERM: how a sound fits these words, compared with the others of its kind. APART: less what it is taken for. EITHER: or that. SILENT, TALK: some
 * directions against others. SCENE: bands of a time. DECADE: the nearest. GROUP: the nearest of all groups */
typedef enum { TAG_TERM, TAG_APART, TAG_EITHER, TAG_SILENT, TAG_TALK, TAG_SCENE, TAG_DECADE, TAG_GROUP } tag_kind_t;
typedef struct {
    const char *path;                                        /* "Mood/Sad/Lonely" */
    uint8_t     kind;
    int16_t     way, up, other;                              /* its direction, that of what it branches from, another one; -1: none */
    int16_t     first, many;                                 /* its kind's directions */
    int16_t     share;                                       /* so many of 1000 songs have it; 0: goes by something else */
    const char *word;                                        /* a genre in the file that says so, "": none */
    uint8_t     surely;                                      /* hardly heard: then the genre decides */
} tag_rule_t;
/* What is usual in a library: of each direction, and of each tag */
typedef struct { uint32_t songs; float mean[TAG_RAWS], std[TAG_RAWS]; struct { float mean, std, cut; } tag[TAGS]; } tag_scale_t;

extern const tag_rule_t  TAG_RULE[TAGS];
extern const float       TAG_STEP[TAG_RAWS], TAG_OFF[TAG_RAWS];
extern const tag_scale_t TAG_USUAL;
extern const char *const TAG_NEW_WAVE, *const TAG_GRUNGE;    /* the bands, each between line ends */
extern const int8_t      TAG_WAY[TAG_RAWS][TAG_DIM];
