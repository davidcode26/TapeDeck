#pragma once
/* For lib/tags.c only; made together with tags_data.c */
#include <stdint.h>

#define TAGS     220
#define TAG_RAWS 322
#define TAG_DIM  256
#define TAG_GROUPS_AT 202                                    /* the directions from here on are the sound groups' */
#define TAGS_VERSION 3                                       /* another one when any of it changes: the tables are made anew */

/* CLUSTERS: it is near one of these sounds, each with a border of its own; over 0 is inside. TALK: some directions against others.
 * GROUP: one of its directions is the nearest of all groups' */
typedef enum { TAG_CLUSTERS, TAG_TALK, TAG_GROUP } tag_kind_t;
typedef struct {
    const char *path;                                        /* "Mood/Sad/Lonely" */
    uint8_t     kind;
    int16_t     way, many;                                   /* its first direction, and how many there are */
    const char *word;                                        /* a genre in the file that says so, "": none */
    uint8_t     surely;                                      /* hardly heard: then the genre decides */
    float       soft;                                        /* a part that lands harder in it needs less of the song: by so much for e times less. 0: half of the song has to be in it */
    float       mean, std;                                   /* what is usual in a large library */
} tag_rule_t;

extern const tag_rule_t  TAG_RULE[TAGS];
extern const float       TAG_STEP[TAG_RAWS], TAG_OFF[TAG_RAWS];
extern const char *const TAG_NEW_WAVE, *const TAG_GRUNGE;    /* the bands, each between line ends */
extern const int8_t      TAG_WAY[TAG_RAWS][TAG_DIM];
