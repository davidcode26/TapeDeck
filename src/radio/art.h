#pragma once
/*
 * Finds the cover of an album on the internet when the user asks for it (art_find.h). A task of its own gets the
 * pictures one after the other, and keeps them until one is saved or another album is looked for. What the servers are told is the
 * album's name and artist. TD_EVT_ART says that there is something new. Only pictures the deck can show count.
 */
#include "lib/thumbs.h"

#define ART_PICS 6

typedef enum { ART_IDLE, ART_BUSY, ART_DONE, ART_NO_WIFI, ART_CROWDED, ART_FAILED } art_state_t;
typedef struct {
    art_state_t state;
    uint32_t    id;                         /* the song it was asked for */
    int         n;                          /* pictures so far. DONE and 0: there are none */
    bool        sure;                       /* DONE: the only one, and it is that album */
} art_status_t;

void art_find(uint32_t id, const char *album, const char *artist);               /* artist "": several */
void art_stop(void);                        /* gives up, and forgets the pictures */
void art_status(art_status_t *out);
bool art_picture(int i, uint16_t *px, char *title, char *about, size_t cap);     /* THUMB_L squared; "1973  •  Album". px may be NULL */
bool art_put(int i, const char *to);                    /* as this file, unless there is one */
bool art_save(int i, const char *song, bool alone);      /* as cover.jpg beside that song, or for it alone: Song.jpg. One that is there already is never touched */
