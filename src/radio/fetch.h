#pragma once
/* Gets an address of the web and takes the answer apart (air.h), going where it is sent. For a task of its own: it
 * waits. http and https; for https the server has to prove who it is. */
#include "musicweb/air.h"

typedef enum { FETCH_OK, FETCH_STOPPED, FETCH_NO_ANSWER, FETCH_REFUSED, FETCH_CANT_PLAY, FETCH_NO_MEMORY } fetch_t;

/* a: lent for the time being, in PSRAM. OK: the server had no more to say (a station: the connection broke).
 * go_on is asked several times a second, but finding and calling the server can take 8 s and more in one piece.
 * home: the address may be one in the house, because the user wrote it. Where a public server sends us never may. */
/* A file (to.file, to.song) is OK when it is whole, or when it ends properly and nobody said how long it is. It may take for
 * ever as long as something comes; go_on is where to stop it, also when it can't be stored. */
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *arg), void *arg);

/* The same for whoever takes it at a pace of their own: begin returns once the answer has begun (some of it may have been handed out
 * then), more waits for the next of it. false: nothing more will come, whether that was all is for the caller to know. end: hangs up;
 * a is lent until then. STOPPED if go_on says so, which begin and more ask as fetch does */
typedef struct fetching fetching_t;
fetch_t fetch_begin(fetching_t **out, air_t *a, const char *url, const air_to_t *to, bool home, bool (*go_on)(void *arg), void *arg);
bool    fetch_more(fetching_t *f);
void    fetch_end(fetching_t *f);
