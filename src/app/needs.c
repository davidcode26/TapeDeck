#include "app/needs.h"
#include "lib/library.h"
#include "server/decks.h"
#include "server/server.h"

song_from_t need_song_from(uint32_t id)
{
    lib_track_t t;
    if (!library_get(id, &t) || !t.served) return SONG_OURS;
    if (!library_lent(id)) return SONG_SERVER;
    return library_elsewhere(id) != LIB_NONE ? SONG_OURS : SONG_DECK;
}

static void song_ask(uint32_t id)
{
    switch (need_song_from(id)) {
    case SONG_DECK:   decks_want(id, LIB_NONE); break;        /* wakes the deck that has it, if it has to, and fetches the file */
    case SONG_SERVER: if (!sv_connected()) sv_connect(); break;
    default: break;
    }
}

static need_is_t song_look(uint32_t id)
{
    char file[DECKS_PATH];
    if (!library_has(id)) return NEED_GONE;
    switch (need_song_from(id)) {
    case SONG_DECK:
        switch (decks_song(id, file)) {
        case DECKS_HERE:   return NEED_HERE;
        case DECKS_COMING: return NEED_COMING;
        default:           return NEED_GONE;
        }
    /* whether a server can be reached can't be known: it is tried, and who waits gives up when that has taken too long */
    case SONG_SERVER: return sv_connected() ? NEED_HERE : sv_server(NULL, 0, NULL) ? NEED_COMING : NEED_GONE;      /* GONE: none is set up */
    default: return NEED_HERE;
    }
}

const need_kind_t need_song = { "song", song_ask, song_look };
