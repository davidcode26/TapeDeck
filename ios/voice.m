/* Playing when Siri, a shortcut or the car asks for it, also with the phone locked and the app not running. */
#import <Foundation/Foundation.h>
#include <stdatomic.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include "ios.h"
#else
static void ios_start(void) { }                     /* a Mac: the deck runs whenever the app does */
#endif
#include "voice.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "lib/library.h"
#include "lib/history.h"
#include "lib/pick.h"
#include "lib/playlist.h"
#include <os/log.h>
/* what is said here goes to the system's log too: a sandboxed Mac app's own log file is closed to other programs */
#define say(...) do { char say_[400]; snprintf(say_, sizeof say_, __VA_ARGS__); fputs(say_, stderr); os_log(OS_LOG_DEFAULT, "%{public}s", say_); } while (0)
#include "radio/directory.h"
#include "app/needs.h"
#include "lib/cover.h"
#include "lib/thumbs.h"
#include "audio/ear.h"
#include "play/player.h"
#include "ui/ui.h"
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

/* Until it plays, with each state it goes through in the log */
static bool wait_to_play(int ms)
{
    deck_state_t was = app_state_get();
    say("voice: waiting for it to play, from %s\n", app_state_name(was));
    for (; ms > 0 && !plays(); ms -= 50) {
        usleep(50000);
        const deck_state_t now = app_state_get();
        if (now != was) say("voice: %s -> %s\n", app_state_name(was), app_state_name(now));
        was = now;
    }
    if (!plays()) say("voice: it doesn't play: %s\n", app_state_name(was));
    return plays();
}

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

/* The deck runs, isn't recording and has songs. *st: what it does now */
static bool can_play(char *why, size_t n, deck_state_t *st, bool songs)
{
    ios_start();
    if (!wait_for(ready, 15000)) { snprintf(why, n, "Tape Deck didn't start."); return false; }
    *st = app_state_get();
    if (*st == DECK_RECORDING || *st == DECK_REC_PAUSED || *st == DECK_REC_STANDBY) { snprintf(why, n, "Tape Deck is recording."); return false; }
    if (songs && !library_count()) { snprintf(why, n, "There are no songs in Tape Deck yet."); return false; }
    return true;
}

/* ---- what the library has, for Siri: a line for each thing, "kind <tab> id <tab> title <tab> artist <tab> album" ----
 * An artist's and an album's id is its name, a song's its path, a tape's its file name: they stay the same from one start to the next. */
static bool line(char **o, const char *end, int kind, const char *id, const char *title, const char *artist, const char *album)
{
    if (end - *o < 1200) return false;
    *o += sprintf(*o, "%d", kind);
    const char *f[] = { id, title, artist, album };
    for (int i = 0; i < 4; i++) {
        *(*o)++ = '\t';
        for (const char *c = f[i]; *c && c - f[i] < 280; c++) *(*o)++ = *c == '\t' || *c == '\n' ? ' ' : *c;
    }
    *(*o)++ = '\n';
    **o = 0;
    return true;
}
/* Where songs came from ("Radio", "Imported", ...: the library's ORIGINS) is given to Siri as tapes: it knows no such thing, and they are
 * played and put on the mix like one. Their id is ORIGIN and the name */
#define ORIGIN "origin:"
#define ORIGINS 24
static const char *origin_of(const char *id) { return strncmp(id, ORIGIN, sizeof ORIGIN - 1) ? NULL : id + sizeof ORIGIN - 1; }
static int origins(char names[ORIGINS][64])
{
    int k = 0;
    pick_rows_t *v = pick_rows(LIB_BY_ORIGIN, NULL, 0);
    pick_row_t r;
    while (v && k < ORIGINS && pick_rows_next(v, &r)) {
        const char *name = library_from_name(r.song);
        if (name && *name) snprintf(names[k++], 64, "%s", name);
    }
    if (v) pick_rows_free(v);
    return k;
}
static bool line(char **o, const char *end, int kind, const char *id, const char *title, const char *artist, const char *album);
static bool origin_line(char **o, const char *end, const char *name)
{
    char id[80];
    snprintf(id, sizeof id, ORIGIN "%s", name);
    return line(o, end, VOICE_TAPE, id, name, "", "");
}

/* Genres likewise: Siri has no such thing, so a genre is a tape of id GENRE and its name, and plays one genre's songs. In the lists
 * its artist field says "Genre", which the search shows below the name */
#define GENRE "genre:"
static const char *genre_of(const char *id) { return strncmp(id, GENRE, sizeof GENRE - 1) ? NULL : id + sizeof GENRE - 1; }
static bool genre_line(char **o, const char *end, const char *name)
{
    char id[80];
    snprintf(id, sizeof id, GENRE "%.64s", name);
    return line(o, end, VOICE_TAPE, id, name, "Genre", "");
}
/* each genre's name to one(); false from it: no more */
static void genres(bool (^one)(const char *name))
{
    pick_rows_t *v = pick_rows(LIB_BY_GENRE, NULL, 0);
    pick_row_t r;
    while (v && pick_rows_next(v, &r)) {
        const char *name = library_text(r.song, LIB_GENRE);
        if (name && *name && strncmp(name, "Unknown", 7) && !one(name)) break;
    }
    if (v) pick_rows_free(v);
}
/* a kept list of songs, an origin or a genre: what a tape's id is of */
static const char *shelf_of(const char *id, pick_by_t *by, lib_by_t *order)
{
    const char *o = origin_of(id), *g = genre_of(id);
    if (by) *by = o ? PICK_ORIGIN : PICK_GENRE;
    if (order) *order = o ? LIB_BY_ORIGIN : LIB_BY_GENRE;
    return o ? o : g;
}

static bool station_named(const char *name, station_t *t)
{
    for (int i = 0, k = saved_count(); i < k; i++) if (saved_get(i, t) && !strcmp(t->name, name)) return true;
    return false;
}
static bool song_line(char **o, const char *end, uint32_t id)
{
    char path[LIB_PATH_MAX], title[LIB_TITLE_MAX], artist[LIB_TITLE_MAX], album[LIB_TITLE_MAX];
    snprintf(artist, sizeof artist, "%s", library_text(id, LIB_ARTIST));
    snprintf(album, sizeof album, "%s", library_text(id, LIB_ALBUM));
    return line(o, end, VOICE_SONG, library_path(id, path), library_title(id, title), artist, album);
}

/* Siri asks several things at once, and the library's search is for one asker at a time */
static NSLock *one(void) { static NSLock *l; static dispatch_once_t o; dispatch_once(&o, ^{ l = [NSLock new]; }); return l; }
static double now_s(void) { return NSDate.date.timeIntervalSince1970; }

static uint32_t find_all(const char *words, char *out, size_t cap);
uint32_t ios_find(const char *words, char *out, size_t cap)
{
    const double t0 = now_s();
    [one() lock];
    const double t1 = now_s();
    const uint32_t n = find_all(words, out, cap);
    [one() unlock];
    say("voice: find, %d letters: %u found, waited %.0f ms, took %.0f ms\n", (int)strlen(words), (unsigned)n, (t1 - t0) * 1000, (now_s() - t1) * 1000);
    return n;
}
static uint32_t find_all(const char *words, char *out, size_t cap)
{
    char *o = out;
    const char *end = out + cap;
    uint32_t made = 0;
    if (cap) *out = 0;
    ios_start();
    if (cap < 1200 || !*words || !wait_for(ready, 15000)) return 0;
    search_t s;
    search_hit_t h[30];
    if (search_open(&s)) {
        const uint32_t n = search_for(&s, words, h, 30);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t k;
            const uint32_t *ids = library_shelf_songs(&s.shelf[h[i].kind], h[i].item, &k);
            if (!k) continue;
            char name[LIB_TITLE_MAX], artist[LIB_TITLE_MAX];
            library_shelf_name(&s.shelf[h[i].kind], h[i].item, name);
            snprintf(artist, sizeof artist, "%s", library_text(ids[0], LIB_ARTIST));
            if (h[i].kind == SEARCH_SONG ? song_line(&o, end, ids[0])
                : h[i].kind == SEARCH_ALBUM ? line(&o, end, VOICE_ALBUM, name, name, artist, "") : line(&o, end, VOICE_ARTIST, name, name, "", "")) made++;
        }
        search_close(&s);
    }
    playlist_t *t = NULL;
    const uint32_t n = playlist_list(TD_TAPE_DIR, &t);
    for (uint32_t i = 0; i < n; i++) if (search_same(t[i].name, words) && line(&o, end, VOICE_TAPE, t[i].name, playlist_title(t[i].name), "", "")) made++;
    free(t);
    char from[ORIGINS][64];
    for (int i = 0, k = origins(from); i < k; i++) if (search_same(from[i], words) && origin_line(&o, end, from[i])) made++;
    {
        char **at = &o;
        __typeof__(made) *count = &made;
        genres(^bool(const char *name) { if (search_same(name, words) && genre_line(at, end, name)) (*count)++; return true; });
    }
    station_t st;
    for (int i = 0, k = saved_count(); i < k; i++) if (saved_get(i, &st) && search_same(st.name, words) && line(&o, end, VOICE_STATION, st.name, st.name, st.place, "")) made++;
    return made;
}

/* The first song that an artist or an album of this name has; LIB_NONE: there is none any more */
static uint32_t first_of(pick_by_t by, const char *name)
{
    pick_t p = { 0 };
    uint32_t id = LIB_NONE;
    if (!pick_named(&p, by, name, NULL)) return LIB_NONE;
    pick_view_t *v = pick_view(&p);
    if (v && !pick_view_next(v, &id)) id = LIB_NONE;
    if (v) pick_view_free(v);
    pick_drop(&p);
    return id;
}

static bool item(int kind, const char *id, char *out, size_t cap);
bool ios_item(int kind, const char *id, char *out, size_t cap)
{
    const double t0 = now_s();
    [one() lock];
    const bool is = item(kind, id, out, cap);
    [one() unlock];
    say("voice: item of kind %d: %s, %.0f ms\n", kind, is ? "there" : "not there", (now_s() - t0) * 1000);
    return is;
}
static bool item(int kind, const char *id, char *out, size_t cap)
{
    char *o = out;
    if (cap) *out = 0;
    ios_start();
    if (cap < 1200 || !*id || !wait_for(ready, 15000)) return false;
    if (kind == VOICE_SONG) {
        const uint32_t s = library_find(id);
        return s != LIB_NONE && song_line(&o, out + cap, s);
    }
    if (kind == VOICE_TAPE && !strcmp(id, VOICE_DECK)) return line(&o, out + cap, VOICE_TAPE, VOICE_DECK, "Tape Deck", "", "");
    if (kind == VOICE_TAPE && genre_of(id)) {
        __block bool is = false;
        char **at = &o;
        genres(^bool(const char *name) { if (strcmp(name, genre_of(id))) return true; is = genre_line(at, out + cap, name); return false; });
        return is;
    }
    if (kind == VOICE_TAPE && origin_of(id)) {
        char from[ORIGINS][64];
        for (int i = 0, k = origins(from); i < k; i++) if (!strcmp(from[i], origin_of(id))) return origin_line(&o, out + cap, from[i]);
        return false;
    }
    if (kind == VOICE_STATION) { station_t st; return station_named(id, &st) && line(&o, out + cap, VOICE_STATION, st.name, st.name, st.place, ""); }
    if (kind == VOICE_TAPE) {
        playlist_t *t = NULL;
        const uint32_t n = playlist_list(TD_TAPE_DIR, &t);
        bool is = false;
        for (uint32_t i = 0; i < n && !is; i++) is = !strcmp(t[i].name, id);
        free(t);
        return is && line(&o, out + cap, VOICE_TAPE, id, playlist_title(id), "", "");
    }
    const uint32_t s = first_of(kind == VOICE_ALBUM ? PICK_ALBUM : PICK_ARTIST, id);
    if (s == LIB_NONE) return false;
    char artist[LIB_TITLE_MAX];
    snprintf(artist, sizeof artist, "%s", kind == VOICE_ALBUM ? library_text(s, LIB_ARTIST) : "");
    return line(&o, out + cap, kind, id, id, artist, "");
}

static bool play_item(int kind, const char *id, bool shuffle, char *why, size_t n);
bool ios_play_item(int kind, const char *id, bool shuffle, char *why, size_t n)
{
    const double t0 = now_s();
    if (n) *why = 0;
    const bool ok = play_item(kind, id, shuffle, why, n);
    say("voice: play of kind %d%s: %s%s, %.0f ms\n", kind, shuffle ? ", shuffled" : "", ok ? "plays" : "no: ", ok ? "" : why, (now_s() - t0) * 1000);
    return ok;
}
/* What is asked for has to be there before it is played: the first songs of it are asked for (app/need.h), and one of them is enough.
 * Songs of the card are there at once; one of another Tape Deck is fetched, and that deck woken for it; a music server is connected to.
 * Nothing is asked beforehand about who can be reached: it is tried, for so long. false: none came, and why says from where */
#define GATHER 5
#define GATHER_MS 15000
static bool gather(const uint32_t *ids, uint32_t k, char *why, size_t n)
{
    need_t *x[GATHER];
    int count = 0;
    for (uint32_t i = 0; i < k && count < GATHER; i++) if ((x[count] = need_ask(&need_song, ids[i], NULL, NULL))) count++;
    if (!count) return true;
    const double t0 = now_s();
    const bool ok = need_wait(x, count, false, GATHER_MS) > 0;
    say("voice: %d songs asked for: %s, %.0f ms\n", count, ok ? "one is here" : "none came", (now_s() - t0) * 1000);
    if (!ok) switch (need_song_from(need_what(x[0]))) {
        case SONG_DECK:   snprintf(why, n, "That is on another Tape Deck, which doesn't answer right now."); break;
        case SONG_SERVER: snprintf(why, n, "That is on your music server, which doesn't answer right now."); break;
        default:          snprintf(why, n, "Tape Deck can't play that right now."); break;
    }
    for (int i = 0; i < count; i++) need_drop(x[i]);
    return ok;
}
static bool gather_named(int kind, const char *id, char *why, size_t n)
{
    uint32_t ids[GATHER], k = 0;
    pick_t p = { 0 };
    if (!pick_named(&p, kind == VOICE_ALBUM ? PICK_ALBUM : PICK_ARTIST, id, NULL)) return true;
    picked_t *c = picked_open(&p, 1);
    while (c && k < GATHER && picked_next(c, &ids[k])) k++;
    if (c) picked_close(c);
    pick_drop(&p);
    return gather(ids, k, why, n);
}

#define FAVORITES 100
bool ios_play(const char *words, char *why, size_t n);
static bool play_item(int kind, const char *id, bool shuffle, char *why, size_t n)
{
    deck_state_t st;
    if (kind == VOICE_TAPE && !strcmp(id, VOICE_DECK)) {          /* "play something": the songs played most, shuffled, but those played more tend to come sooner */
        td_list_req_t top = { .ids = malloc(FAVORITES * sizeof(uint32_t)), .first = LIB_NONE, .shuffle = true, .often = true };
        lib_shelf_t most;                              /* the shelf, not pick_rows: those are all songs by title for this one */
        if (top.ids && library_shelf(LIB_BY_PLAYS, NULL, 0, &most)) {
            for (uint32_t i = 0; i < most.n && top.n < FAVORITES; i++) top.ids[top.n++] = most.ids[i];
            library_shelf_free(&most);
        }
        say("voice: play something: the %u played most\n", (unsigned)top.n);
        if (!top.n) { free(top.ids); return ios_play("", why, n); }          /* nothing was played yet: the PLAY key */
        if (!can_play(why, n, &st, true) || !gather(top.ids, top.n, why, n)) { free(top.ids); return false; }
        if (td_post(TD_EVT_UI_PLAY_LIST, &top, sizeof top) != ESP_OK) free(top.ids);
        if (wait_to_play(10000)) return true;
        snprintf(why, n, "Tape Deck has nothing to play right now.");
        return false;
    }
    if (kind == VOICE_TAPE && !strncmp(id, VOICE_NEW, strlen(VOICE_NEW))) { snprintf(why, n, "There is no tape called %.60s in Tape Deck.", id + strlen(VOICE_NEW)); return false; }
    if (!can_play(why, n, &st, kind != VOICE_STATION)) return false;
    if (kind == VOICE_STATION) {
        station_t t;
        if (!station_named(id, &t)) { snprintf(why, n, "That station isn't saved in Tape Deck any more."); return false; }
        td_post(TD_EVT_UI_TUNE, &t, sizeof t);
        if (wait_for(plays, 15000)) return true;
        snprintf(why, n, "Tape Deck couldn't tune in to that station.");
        return false;
    }
    td_list_req_t r = { .first = LIB_NONE, .shuffle = shuffle || app_settings()->shuffle };
    if (kind == VOICE_SONG) {                            /* that one, and on from it */
        uint32_t s = library_find(id);
        if (s == LIB_NONE) { snprintf(why, n, "That song isn't in Tape Deck any more."); return false; }
        if (!gather(&s, 1, why, n)) return false;
        td_post(TD_EVT_UI_PLAY_TRACK, &s, sizeof s);
    } else {
        pick_by_t shelf = PICK_ORIGIN;
        lib_by_t order = LIB_BY_ORIGIN;
        const char *from = kind == VOICE_TAPE ? shelf_of(id, &shelf, &order) : NULL;
        if (kind == VOICE_TAPE && !from) snprintf(r.tape, sizeof r.tape, "%s", id);
        else {
            if (!from && !gather_named(kind, id, why, n)) return false;                                           /* an artist's albums one after another, an album in the order of its tracks */
            pick_t p = { 0 };
            if (pick_named(&p, from ? shelf : kind == VOICE_ALBUM ? PICK_ALBUM : PICK_ARTIST, from ? from : id, NULL)) {
                r.picks = picks_in_order(&p, 1, from ? order : kind == VOICE_ALBUM ? LIB_BY_ALBUM : LIB_BY_ARTIST);
                pick_drop(&p);
            }
            if (!r.picks) { snprintf(why, n, "Tape Deck is out of memory."); return false; }
            r.npicks = 1;
        }
        if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) pick_free(r.picks, r.npicks);
    }
    if (st == DECK_PLAYING || wait_to_play(10000)) return true;
    snprintf(why, n, "Tape Deck has nothing to play right now.");
    return false;
}

bool ios_play(const char *words, char *why, size_t n)
{
    deck_state_t st;
    if (!can_play(why, n, &st, true)) return false;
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
        if (!(song != LIB_NONE ? gather(&song, 1, why, n) : gather(r.ids, r.n, why, n))) { free(r.ids); return false; }
        if (song != LIB_NONE) td_post(TD_EVT_UI_PLAY_TRACK, &song, sizeof song);
        else if (td_post(TD_EVT_UI_PLAY_LIST, &r, sizeof r) != ESP_OK) free(r.ids);
        if (st == DECK_PLAYING) return true;
    }
    if (wait_to_play(10000)) return true;
    snprintf(why, n, "Tape Deck has nothing to play right now.");
    return false;
}

void ios_play_soon(void) { dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ char why[300]; if (!ios_play("", why, sizeof why)) fprintf(stderr, "play: %s\n", why); }); }

/* Every artist, album or tape, a line each as ios_find gives them: for the phone's own index, which Siri looks in first. malloc'd; NULL: none */
/* A soundscape has no end, so it never counts as played: while one plays, iOS is told of it every SCAPE_TOLD_S, as of a song that
 * was played (ios_voice_used). Looked at once a minute; a paused minute doesn't count */
#define SCAPE_TOLD_S 300
void ios_voice_used(const char *path);
static char s_scape[LIB_PATH_MAX];                     /* the one that plays, "" if none; on the main queue */
static void scape_plays(const char *path)
{
    const size_t len = path ? strlen(path) : 0;
    NSString *is = len > 6 && !strcmp(path + len - 6, ".scape") ? @(path) : nil;
    dispatch_async(dispatch_get_main_queue(), ^{
        static dispatch_source_t tick;
        static int played;                             /* seconds of it since iOS was told */
        if (!!is == !!s_scape[0] && (!is || !strcmp(is.UTF8String, s_scape))) return;
        snprintf(s_scape, sizeof s_scape, "%s", is ? is.UTF8String : "");
        played = 0;
        if (tick) { dispatch_source_cancel(tick); tick = nil; }
        if (!is) return;
        tick = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        dispatch_source_set_timer(tick, dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), 60 * NSEC_PER_SEC, 5 * NSEC_PER_SEC);
        dispatch_source_set_event_handler(tick, ^{
            if (app_state_get() != DECK_PLAYING) return;
            if ((played += 60) < SCAPE_TOLD_S) return;
            played = 0;
            say("voice: a soundscape has played for %d minutes more\n", SCAPE_TOLD_S / 60);
            ios_voice_used(s_scape);
        });
        dispatch_resume(tick);
    });
}

/* What begins to play, however it was started, is told to iOS (ios_voice_donate, ios/Voice.swift): an album once while its songs follow
 * one another, a station, or a song that has no album */
void ios_voice_donate(int kind, const char *what);
static void played(void *arg, esp_event_base_t b, int32_t ev, void *data)
{
    (void)arg; (void)b; (void)ev;
    const td_now_playing_t *n = data;
    static char was[LIB_PATH_MAX + 4];
    char is[LIB_PATH_MAX + 4], at[LIB_PATH_MAX];
    int kind = VOICE_SONG;
    const char *what = "";
    scape_plays(n->radio || n->id == LIB_NONE ? NULL : library_path(n->id, at));
    if (!n->radio) return;                             /* a song: when it counts as played (used, below) */
    kind = VOICE_STATION; what = n->album;
    if (!what || !*what) return;
    snprintf(is, sizeof is, "%d:%s", kind, what);
    if (!strcmp(is, was)) return;
    snprintf(was, sizeof was, "%s", is);
    ios_voice_donate(kind, what);
}

/* A song was written into the history: played long enough to count, or heard in the room. The library counts it as before, and iOS
 * is told that the song, its album and its artist were used just now (ios_voice_used, ios/Voice.swift) */
static void used(const char *path, const char *track, const char *artist, const char *title, uint32_t order)
{
    library_heard(path, track, artist, title, order);
    if (path && *path) ios_voice_used(path);
}

/* A song of each album, as of when they were last listed. To look for one means going through the whole library, and the system asks for the
 * covers of thousands of albums, several at a time: so the window stood still for half a minute, for want of its turn at the library */
static NSDictionary<NSString *, NSNumber *> *s_song_of;      /* under @synchronized(one()) */
static uint32_t album_song(const char *name)
{
    NSNumber *at = nil;
    bool listed;
    @synchronized (one()) { listed = s_song_of != nil; at = s_song_of[@(name) ?: @""]; }
    if (at && library_has(at.unsignedIntValue) && !strcmp(library_text(at.unsignedIntValue, LIB_ALBUM), name)) return at.unsignedIntValue;
    return listed && !at ? LIB_NONE : first_of(PICK_ALBUM, name);
}

char *ios_list(int kind)
{
    ios_start();
    if (!wait_for(ready, 15000)) return NULL;
    static _Atomic bool watched;
    if (!atomic_exchange(&watched, true)) { td_subscribe(TD_EVT_PLAYBACK_TRACK, played, NULL); history_on_played(used); }
    size_t cap = 1 << 16, n = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    *out = 0;
    [one() lock];
    if (kind == VOICE_STATION) {
        station_t st;
        for (int i = 0, k = saved_count(); i < k; i++) {
            if (!saved_get(i, &st)) continue;
            if (cap - n < 1200) { char *b = realloc(out, cap *= 2); if (!b) break; out = b; }
            char *o = out + n;
            line(&o, out + cap, VOICE_STATION, st.name, st.name, st.place, "");
            n = (size_t)(o - out);
        }
    } else if (kind == VOICE_TAPE) {
        playlist_t *t = NULL;
        const uint32_t k = playlist_list(TD_TAPE_DIR, &t);
        for (uint32_t i = 0; i < k; i++) {
            if (cap - n < 1200) { char *b = realloc(out, cap *= 2); if (!b) break; out = b; }
            char *o = out + n;
            line(&o, out + cap, VOICE_TAPE, t[i].name, playlist_title(t[i].name), "", "");
            n = (size_t)(o - out);
        }
        free(t);
        char from[ORIGINS][64];
        for (int i = 0, c = origins(from); i < c; i++) {
            if (cap - n < 1200) { char *b = realloc(out, cap *= 2); if (!b) break; out = b; }
            char *o = out + n;
            origin_line(&o, out + cap, from[i]);
            n = (size_t)(o - out);
        }
        {
            __block char *all = out;
            __block size_t len = n, room = cap;
            genres(^bool(const char *name) {
                if (room - len < 1200) { char *b = realloc(all, room *= 2); if (!b) return false; all = b; }
                char *o = all + len;
                genre_line(&o, all + room, name);
                len = (size_t)(o - all);
                return true;
            });
            out = all; n = len; cap = room;
        }
    } else {
        pick_rows_t *v = pick_rows(kind == VOICE_SONG ? LIB_BY_SONG : kind == VOICE_ALBUM ? LIB_BY_ALBUM : LIB_BY_ARTIST, NULL, 0);
        pick_row_t r;
        NSMutableDictionary<NSString *, NSNumber *> *song_of = kind == VOICE_ALBUM ? [NSMutableDictionary new] : nil;
        while (v && pick_rows_next(v, &r)) {
            if (cap - n < 1200) { char *b = realloc(out, cap *= 2); if (!b) break; out = b; }
            if (kind == VOICE_SONG) { char *o = out + n; song_line(&o, out + cap, r.song); n = (size_t)(o - out); continue; }
            char name[LIB_TITLE_MAX], artist[LIB_TITLE_MAX];
            snprintf(name, sizeof name, "%s", library_text(r.song, kind == VOICE_ALBUM ? LIB_ALBUM : LIB_ARTIST));
            snprintf(artist, sizeof artist, "%s", kind == VOICE_ALBUM ? library_text(r.song, LIB_ARTIST) : "");
            if (!*name) continue;
            NSString *is = song_of ? @(name) : nil;
            if (is && !song_of[is]) song_of[is] = @(r.song);
            char *o = out + n;
            line(&o, out + cap, kind, name, name, artist, "");
            n = (size_t)(o - out);
        }
        if (v) pick_rows_free(v);
        if (v && song_of) @synchronized (one()) { s_song_of = song_of; }
    }
    [one() unlock];
    return out;
}

/* how many songs there are: when that changes, the index is written anew */
uint32_t ios_voice_songs(void) { return mac_ready ? library_count() : 0; }

void ios_voice_said(const char *what) { say("voice: %s\n", what); }

#if TARGET_OS_SIMULATOR || !TARGET_OS_IPHONE          /* TD_VOICE=words: what Siri would be given for them, in the log, and the first of it is played */
__attribute__((constructor)) static void try_it(void)
{
    const char *w = getenv("TD_VOICE");
    if (!w) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 6 * NSEC_PER_SEC), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        static char out[20 * 1200], one_of[1200], why[300];
        ios_find(w, out, sizeof out);
        fprintf(stderr, "%s", out);
        int kind = atoi(out);
        char *id = strchr(out, '\t'), *end = id ? strchr(id + 1, '\t') : NULL;
        if (!end) return;
        *end = 0;
        ios_item(kind, id + 1, one_of, sizeof one_of);
        fprintf(stderr, "%s", one_of);
        ios_play_item(kind, id + 1, false, why, sizeof why);
        bool ios_key(int what, char *why, size_t n);
        sleep(2);
        ios_key(VOICE_NEXT, why, sizeof why);          /* not REC: no test records from the microphones */
        ios_key(VOICE_PREV, why, sizeof why);
        ios_key(VOICE_STOP, why, sizeof why);
        ios_play_item(VOICE_TAPE, VOICE_DECK, false, why, sizeof why);          /* "play something" */
        ios_add_item(kind, id + 1, why, sizeof why);
        for (int i = 0; i < 2; i++) { ios_tape_add(kind, id + 1, VOICE_NEW "Try-out", why, sizeof why); say("voice: %s\n", why); }       /* makes it, then adds to it */
        for (int k = VOICE_ARTIST; k <= VOICE_STATION; k++) if (k != VOICE_SONG) {
            char *l = ios_list(k);
            int lines = 0;
            for (const char *c = l; c && *c; c++) lines += *c == '\n';
            say("voice: all of kind %d: %d\n", k, lines);
            free(l);
        }
    });
}
#endif

bool ios_add_item(int kind, const char *id, char *why, size_t n)
{
    deck_state_t st;
    if (n) *why = 0;
    if (!can_play(why, n, &st, true)) return false;
    if (kind == VOICE_STATION) { snprintf(why, n, "A radio station can't go on the mix."); return false; }
    if (kind == VOICE_TAPE && !strcmp(id, VOICE_DECK)) return true;          /* what is in the deck is in it */
    if (kind == VOICE_SONG) {
        const uint32_t s = library_find(id);
        if (s == LIB_NONE) { snprintf(why, n, "That song isn't in Tape Deck any more."); return false; }
        ui_mix_add(PICK_TRACK, NULL, s);
    } else if (kind == VOICE_TAPE && origin_of(id)) ui_mix_add(PICK_ORIGIN, origin_of(id), LIB_NONE);
    else if (kind == VOICE_TAPE && genre_of(id)) ui_mix_add(PICK_GENRE, genre_of(id), LIB_NONE);
    else ui_mix_add(kind == VOICE_ARTIST ? PICK_ARTIST : kind == VOICE_ALBUM ? PICK_ALBUM : PICK_TAPE, id, LIB_NONE);
    say("voice: one more of kind %d on the mix\n", kind);
    return true;
}

static bool records(void) { return app_state_get() == DECK_RECORDING; }
static bool rec_waits(void) { const deck_state_t s = app_state_get(); return s == DECK_REC_STANDBY || s == DECK_RECORDING; }
/* a tape that was stopped stays in, with its speaker: that is stopped too */
static bool stopped(void) { const deck_state_t s = app_state_get(); return s == DECK_STOPPED || s == DECK_SPEAKER_PICK; }
static bool key(int what, char *why, size_t n)
{
    ios_start();
    if (!wait_for(ready, 15000)) { snprintf(why, n, "Tape Deck didn't start."); return false; }
    const deck_state_t st = app_state_get();
    switch (what) {
    case VOICE_REC:
        if (st == DECK_RECORDING) return true;
        if (st == DECK_REC_PAUSED) { td_key(TD_KEY_PAUSE, false); return wait_for(records, 3000); }
        if (st != DECK_REC_STANDBY) td_key(TD_KEY_REC, false);              /* stops what plays, and the microphones come on */
        if (!wait_for(rec_waits, 5000)) { snprintf(why, n, "Tape Deck can't record right now: is the microphone allowed, and is there room?"); return false; }
        if (!records()) td_key(TD_KEY_REC, false);                          /* and the tape runs */
        if (wait_for(records, 5000)) return true;
        snprintf(why, n, "Tape Deck is ready to record, but the tape didn't start.");
        return false;
    case VOICE_NEXT: case VOICE_PREV:
        if (st != DECK_PLAYING && st != DECK_PAUSED) { snprintf(why, n, "Nothing is playing in Tape Deck."); return false; }
        td_key(what == VOICE_NEXT ? TD_KEY_FF : TD_KEY_REW, false);
        return true;
    default:
        if (!stopped()) td_key(TD_KEY_STOP, false);
        if (wait_for(stopped, 5000)) return true;
        snprintf(why, n, "Tape Deck didn't stop.");
        return false;
    }
}
bool ios_key(int what, char *why, size_t n)
{
    if (n) *why = 0;
    const bool ok = key(what, why, n);
    say("voice: key %d: %s%s\n", what, ok ? "done" : "no: ", ok ? "" : why);
    return ok;
}

uint32_t ios_nearby_song(void);         /* ios/nearby.m */
void ios_now(char *out, size_t cap)
{
    lib_track_t t;
    station_t st;
    *out = 0;
    if (!mac_ready) { snprintf(out, cap, "Tape Deck isn't running."); return; }
    const deck_state_t s = app_state_get();
    uint32_t id = LIB_NONE;
    const char *how = "";
    if (s == DECK_RECORDING || s == DECK_REC_PAUSED) { snprintf(out, cap, "Tape Deck is recording."); return; }
    if (s == DECK_PLAYING || s == DECK_PAUSED) {
        if (app_station_get(&st)) { snprintf(out, cap, "%s, on the radio.", st.name); return; }
        id = player_current_id();
        how = s == DECK_PAUSED ? ", paused" : "";
    } else if ((id = ios_nearby_song()) != LIB_NONE) how = ", heard nearby";
    if (id == LIB_NONE || !library_get(id, &t)) snprintf(out, cap, ear_listening() ? "Tape Deck is listening, and doesn't know the song." : "Nothing is playing in Tape Deck.");
    else if (t.artist[0]) snprintf(out, cap, "%.90s by %.70s%s.", t.title, t.artist, how);
    else snprintf(out, cap, "%.90s%s.", t.title, how);
    say("voice: asked what plays\n");
}

#define TAPE_ADD 500            /* an artist's or an album's songs at once */
bool ios_tape_add(int kind, const char *id, const char *tape, char *said, size_t n)
{
    if (n) *said = 0;
    if (!mac_ready) { snprintf(said, n, "Tape Deck isn't ready yet."); return false; }
    if (kind != VOICE_SONG && kind != VOICE_ARTIST && kind != VOICE_ALBUM) { snprintf(said, n, "Only songs, albums and artists go on a tape."); return false; }
    if (origin_of(tape) || genre_of(tape) || !strcmp(tape, VOICE_DECK)) { snprintf(said, n, "That isn't a tape that songs can be added to."); return false; }
    uint32_t *ids = malloc(TAPE_ADD * sizeof *ids), k = 0;
    if (!ids) return false;
    if (kind == VOICE_SONG) { if ((ids[0] = library_find(id)) != LIB_NONE) k = 1; }
    else {
        pick_t p = { 0 };
        if (pick_named(&p, kind == VOICE_ALBUM ? PICK_ALBUM : PICK_ARTIST, id, NULL)) {
            picked_t *c = picked_open(&p, 1);
            while (c && k < TAPE_ADD && picked_next(c, &ids[k])) k++;
            if (c) picked_close(c);
            pick_drop(&p);
        }
    }
    if (!k) { free(ids); snprintf(said, n, "That isn't in Tape Deck any more."); return false; }
    const bool fresh = !strncmp(tape, VOICE_NEW, strlen(VOICE_NEW));
    const char *name = fresh ? tape + strlen(VOICE_NEW) : tape;
    playlist_t *t = NULL, is = { "" };
    const uint32_t count = playlist_list(TD_TAPE_DIR, &t);
    for (uint32_t i = 0; i < count && !is.name[0]; i++) if (!strcmp(t[i].name, name)) is = t[i];
    for (uint32_t i = 0; i < count && !is.name[0]; i++) if (!strcasecmp(playlist_title(t[i].name), name)) is = t[i];        /* "summer" is "Tape 07 Summer", too */
    free(t);
    bool ok = true, made = false;
    if (is.name[0]) for (uint32_t i = 0; ok && i < k; i++) ok = playlist_add(TD_TAPE_DIR, is.name, ids[i]) == 0;
    else if (!fresh) { free(ids); snprintf(said, n, "That tape isn't in Tape Deck any more."); return false; }
    else {
        playlist_t mix;
        ok = playlist_save_mix(TD_TAPE_DIR, ids, k, &mix) == 0;
        if (ok && playlist_rename(TD_TAPE_DIR, mix.name, name, &is) != 0) is = mix;          /* a name that can't be a file's: it stays "Mix 07" */
        made = ok;
    }
    free(ids);
    say("voice: %u songs %s tape: %s\n", (unsigned)k, made ? "on a new" : "added to a", ok ? "done" : "failed");
    if (!ok) { snprintf(said, n, "Tape Deck couldn't write the tape."); return false; }
    char what[40];
    if (k == 1) snprintf(what, sizeof what, "That"); else snprintf(what, sizeof what, "%u songs", (unsigned)k);
    snprintf(said, n, made ? "%s %s on a new tape, %.60s." : "%s %s on the tape %.60s now.", what, k == 1 ? "is" : "are", playlist_title(is.name));
    return true;
}

bool ios_voice_cover(int kind, const char *id, uint8_t **img, size_t *len)
{
    *img = NULL;
    *len = 0;
    if (!mac_ready) return false;
    static NSLock *l;                        /* one at a time: the system asks for many at once, and the files and the library are the window's too */
    static dispatch_once_t o;
    dispatch_once(&o, ^{ l = [NSLock new]; });
    [l lock];
    uint32_t song = LIB_NONE;
    if (kind == VOICE_SONG) song = library_find(id);
    else if (kind == VOICE_ALBUM) song = album_song(id);
    lib_track_t *t = song == LIB_NONE ? NULL : malloc(sizeof *t);
    const bool is = t && library_get(song, t) && cover_load(t, img, len) && *img && *len;
    if (!is) { free(*img); *img = NULL; }
    free(t);
    [l unlock];
    return is;
}
