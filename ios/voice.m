/* Playing when Siri, a shortcut or the car asks for it, also with the phone locked and the app not running. */
#import <Foundation/Foundation.h>
#include "ios.h"
#include "voice.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/search.h"
#include "rec/recorder.h"
#include <strings.h>

static bool wait_for(bool (*it)(void), int ms)
{
    for (; ms > 0 && !it(); ms -= 50) usleep(50000);
    return it();
}
static bool ready(void) { return mac_ready; }
static bool plays(void) { return app_state_get() == DECK_PLAYING; }

static bool tape(const char *words, bool whole, td_list_req_t *r)
{
    playlist_t *t = NULL;
    const uint32_t n = playlist_list(TD_TAPE_DIR, &t);
    for (uint32_t i = 0; i < n && !r->n; i++) {
        const char *name = playlist_title(t[i].name);
        if (whole ? !strcasecmp(name, words) || !strcasecmp(t[i].name, words) : search_same(t[i].name, words)) {
            free(r->ids);
            r->ids = NULL;
            r->n = playlist_load(TD_TAPE_DIR, t[i].name, &r->ids);
        }
    }
    free(t);
    return r->n;
}

/* A name that is just that comes before one that only has the words in it; of equals an artist, an album, a tape, a song. *song: that one, and on from it.
 * by: only what is this artist's; NULL: anybody's */
static bool find(const char *words, const char *by, td_list_req_t *r, uint32_t *song)
{
    search_t s;
    search_hit_t h[60];
    if (!search_open(&s)) return false;
    uint32_t n = search_for(&s, words, h, 60);
    if (by) {
        uint32_t left = 0, k;
        for (uint32_t i = 0; i < n; i++) if (search_same(library_text(library_shelf_songs(&s.shelf[h[i].kind], h[i].item, &k)[0], LIB_ARTIST), by)) h[left++] = h[i];
        n = left;
    }
    int best = -1;
    for (uint32_t i = 0; i < n && best < 0; i++) if (!strcasecmp(library_shelf_name(&s.shelf[h[i].kind], h[i].item, LIB_ROOM), words)) best = (int)i;
    if (!by && (best < 0 || h[best].kind == SEARCH_SONG) && tape(words, true, r)) { search_close(&s); return true; }
    if (best < 0 && n) best = 0;
    if (!by && (best < 0 || h[best].kind == SEARCH_SONG) && best <= 0 && tape(words, false, r)) { search_close(&s); return true; }
    if (best >= 0) {
        uint32_t k;
        const uint32_t *ids = library_shelf_songs(&s.shelf[h[best].kind], h[best].item, &k);
        if (h[best].kind == SEARCH_SONG) *song = ids[0];
        else if ((r->ids = malloc(k * sizeof *ids))) { memcpy(r->ids, ids, k * sizeof *ids); r->n = k; }
    }
    search_close(&s);
    return r->n || *song != LIB_NONE;
}

bool ios_play(const char *words, char *why, size_t n)
{
    ios_start();
    if (!wait_for(ready, 15000)) { snprintf(why, n, "Tape Deck didn't start."); return false; }
    const deck_state_t st = app_state_get();
    if (st == DECK_RECORDING || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY) { snprintf(why, n, "Tape Deck is recording."); return false; }
    if (!library_count()) { snprintf(why, n, "There are no songs in Tape Deck yet."); return false; }
    if (!*words) {
        if (st == DECK_PLAYING) return true;
        td_key(TD_KEY_PLAY, false);
    } else {
        td_list_req_t r = { .first = LIB_NONE, .shuffle = app_settings()->shuffle };
        uint32_t song = LIB_NONE;
        bool found = find(words, NULL, &r, &song);
        const char *by = strcasestr(words, " by ");      /* "Blue by Joni Mitchell" */
        if (!found && by && by > words) {
            char t[200];
            snprintf(t, sizeof t, "%.*s", (int)(by - words), words);
            found = find(t, by + 4, &r, &song);
        }
        if (!found) { free(r.ids); snprintf(why, n, "I can't find %s in Tape Deck.", words); return false; }
        if (song != LIB_NONE) td_post(TD_EVT_UI_PLAY_TRACK, &song, sizeof song);
        else if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) free(r.ids);
        if (st == DECK_PLAYING) return true;
    }
    if (wait_for(plays, 10000)) return true;
    snprintf(why, n, "Tape Deck has nothing to play right now.");
    return false;
}

void ios_play_soon(void) { dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ char why[300]; if (!ios_play("", why, sizeof why)) fprintf(stderr, "play: %s\n", why); }); }
