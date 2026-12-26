#pragma once
/*
 * A song's file on a music server, read as if it were a file here (audiofiles/bigfile.h): what is asked for comes from where the
 * connection is, or a new one is made that begins there. The last 64 KB are kept, for steps back. For the tuner's task: it waits. One at a time.
 */
#include "audiofiles/bigfile.h"
#include "radio/fetch.h"

typedef struct {
    const char *id;                          /* of the server's song; stays the caller's, as long as it is open */
    uint64_t    size;                        /* as the server's list has it: for a server that doesn't say so when it sends it. 0: unknown */
    bool      (*go_on)(void *arg);
    bool      (*again)(void *arg, fetch_t why, bool news);     /* no answer, or it broke off. Waits a while; false: that's enough. news: something had come */
    void       *arg;
} far_ask_t;

bf_t   *far_open(air_t *a, const far_ask_t *ask);        /* a is lent. NULL: no memory. Nothing is asked yet */
/* Some servers can't begin in the middle. Then all before it has to come first: with patience it does, else that is a FETCH_CANT_PLAY */
void    far_patient(bool on);
fetch_t far_trouble(void);                   /* why no more can be read; OK: nothing has gone wrong */
