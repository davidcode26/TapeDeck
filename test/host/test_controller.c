/* What the deck does with its keys and with what happens: the real controller and state machine (src/app), with everything they
 * give orders to pretended. Each order is written down by name. Functions whose orders don't matter here: stubs_controller.c */
#include "radio/art.h"
#include "radio/words.h"
#include "fake.h"
#include "app/app_controller.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/power.h"
#include "app/update.h"
#include "work/jobs.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "bt/bt_known.h"
#include "bt/bt_sink.h"
#include "bt/bt_source.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "lib/library.h"
#include "play/player.h"
#include "radio/directory.h"
#include "radio/radio.h"
#include "rec/recorder.h"
#include "server/server.h"
#include "ui/ui.h"
#include <stdarg.h>

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s   [%s]\n", __FILE__, __LINE__, #c, s_log); s_bad++; } } while (0)

/* ---- what was ordered since the last clear() ---- */
static char s_log[8000];
static void note(const char *f, ...)
{
    const size_t n = strlen(s_log);
    va_list a; va_start(a, f);
    vsnprintf(s_log + n, sizeof s_log - n, f, a);
    va_end(a);
    strlcat(s_log, "; ", sizeof s_log);
}
static void clear(void) { s_log[0] = 0; }
static int times(const char *what)
{
    char w[100]; int n = 0;
    snprintf(w, sizeof w, "%s; ", what);
    for (const char *p = s_log; (p = strstr(p, w)); p += strlen(w)) n += p == s_log || p[-1] == ' ';
    return n;
}
static bool did(const char *what) { return times(what) > 0; }

/* ---- the event loop: one after the other, as they came ---- */
typedef struct { int32_t id; uint8_t d[1200]; } ev_t;
static ev_t s_ev[64]; static int s_n_ev;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static esp_event_handler_t s_on;
esp_err_t td_subscribe(int32_t id, esp_event_handler_t h, void *arg) { (void)id; (void)arg; s_on = h; return 0; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    pthread_mutex_lock(&s_m);
    if (n > sizeof s_ev->d || s_n_ev == 64) abort();
    s_ev[s_n_ev].id = (int32_t)id;
    if (n) memcpy(s_ev[s_n_ev].d, d, n);
    s_n_ev++;
    pthread_mutex_unlock(&s_m);
    return 0;
}
static bool run(void)                        /* false: there was nothing */
{
    static _Alignas(8) ev_t e;
    bool any = false;
    for (;; any = true) {
        pthread_mutex_lock(&s_m);
        const bool there = s_n_ev > 0;
        if (there) { e = s_ev[0]; memmove(s_ev, s_ev + 1, (size_t)--s_n_ev * sizeof *s_ev); }
        pthread_mutex_unlock(&s_m);
        if (!there) return any;
        static _Alignas(8) uint8_t d[sizeof e.d];
        memcpy(d, e.d, sizeof d);
        s_on(NULL, "", e.id, d);
    }
}
static void event(td_event_id_t id, const void *d, size_t n) { td_post(id, d, n); run(); }
static void key(td_key_t k)      { const td_key_event_t e = { .key = k }; event(TD_EVT_KEY, &e, sizeof e); }
static void remote(td_key_t k)   { const td_key_event_t e = { .key = k }; event(TD_EVT_SPEAKER_REMOTE, &e, sizeof e); }
static void wind(int dir)        { const int8_t d = (int8_t)dir; event(TD_EVT_WIND, &d, sizeof d); }
static void at(uint32_t ms)      { event(TD_EVT_PLAYBACK_POS, &ms, sizeof ms); }
static void set(td_setting_t w, int32_t v) { const td_setting_change_t c = { w, v }; event(TD_EVT_UI_SETTING, &c, sizeof c); }

/* ---- the player: songs 0 to 3 are on the card, 4 to 7 on a music server ---- */
#define SONGS 8
#define SERVED 4
static uint32_t s_id = LIB_NONE; static bool s_radio, s_speaker = true, s_winds;
static void says(td_play_state_t s) { td_post(TD_EVT_PLAYBACK_STATE, &s, sizeof s); }
static void song(uint32_t id)
{
    s_id = id; s_radio = false;
    td_now_playing_t np = { .id = id, .title = "Song", .duration_ms = 200000 };
    td_post(TD_EVT_PLAYBACK_TRACK, &np, sizeof np);
}
static void plays(void) { says(s_speaker ? TD_PLAY_PLAYING : TD_PLAY_WAITING); }
esp_err_t player_play_at(uint32_t id, bool sh, uint32_t ms) { (void)sh; note("play %u at %u", id, ms); song(id); plays(); return 0; }
static char *list(const uint32_t *ids, uint32_t n) { static char s[64]; s[0] = 0; for (uint32_t i = 0; i < n && i < 9; i++) snprintf(s + strlen(s), sizeof s - strlen(s), "%u,", ids[i]); return s; }
esp_err_t player_play_list_at(uint32_t *ids, uint32_t n, uint32_t first, bool sh, uint32_t ms)
{
    (void)sh; if (first == LIB_NONE) first = ids[0];
    note("play %u at %u of %s", first, ms, list(ids, n)); free(ids); song(first); plays(); return 0;
}
esp_err_t player_play_list(uint32_t *ids, uint32_t n, uint32_t first, bool sh) { return player_play_list_at(ids, n, first, sh, 0); }
/* what plays is said (lib/pick.h): here always by lists */
static char *T(const char *t) { return t ? (char *)t : ""; }
static char *said(const pick_t *p, uint32_t n, bool card)
{
    static char s[96]; s[0] = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i].by == PICK_TAPE) snprintf(s + strlen(s), sizeof s - strlen(s), "tape:%s,", T(p[i].text));
        if (p[i].by == PICK_ARTIST) snprintf(s + strlen(s), sizeof s - strlen(s), "artist:%s,", T(p[i].text));
        for (uint32_t j = 0; j < p[i].n; j++) if (!card || !library_served(p[i].ids[j])) snprintf(s + strlen(s), sizeof s - strlen(s), "%u,", p[i].ids[j]);
    }
    return s;
}
void pick_free(pick_t *p, uint32_t n) { for (uint32_t i = 0; p && i < n; i++) { free(p[i].ids); free(p[i].text); } free(p); }
bool pick_named(pick_t *p, pick_by_t by, const char *text, const char *dir) { (void)dir; memset(p, 0, sizeof *p); p->by = by; p->text = strdup(text); return true; }
pick_t *pick_copy(const pick_t *p, uint32_t n)
{
    pick_t *c = n ? calloc(n, sizeof *c) : NULL;
    for (uint32_t i = 0; c && i < n; i++) { c[i] = p[i]; if (p[i].text) c[i].text = strdup(p[i].text); if (p[i].n) { c[i].ids = malloc(p[i].n * 4); memcpy(c[i].ids, p[i].ids, p[i].n * 4); } }
    return c;
}
bool pick_same(const pick_t *a, const pick_t *b) { return a->by == b->by && !strcmp(T(a->text), T(b->text)) && a->n == b->n && (!a->n || !memcmp(a->ids, b->ids, a->n * 4)); }
bool picks_take(const pick_t *p, uint32_t n, uint32_t id) { for (uint32_t k = 0; k < n; k++) for (uint32_t j = 0; j < p[k].n; j++) if (p[k].ids[j] == id) return true; return false; }
bool pick_takes(const pick_t *p, uint32_t id) { for (uint32_t j = 0; j < p->n; j++) if (p->ids[j] == id) return true; return false; }
bool pick_save(const char *f, const pick_t *p, uint32_t n) { (void)f; const char *s = said(p, n, true); if (*s) note("tape %s", s); return true; }
pick_t *pick_load(const char *f, uint32_t *n) { (void)f; *n = 0; return NULL; }
struct picked { const pick_t *p; uint32_t n, k, j; };
picked_t *picked_open(const pick_t *p, uint32_t n) { picked_t *v = calloc(1, sizeof *v); v->p = p; v->n = n; return v; }
bool picked_next(void *c, uint32_t *id) { picked_t *v = c; for (; v->k < v->n; v->k++, v->j = 0) if (v->j < v->p[v->k].n) { *id = v->p[v->k].ids[v->j++]; return true; } return false; }
void picked_close(picked_t *v) { free(v); }
esp_err_t player_play_picks_at(pick_t *p, uint32_t n, uint32_t first, bool sh, uint32_t ms)
{
    (void)sh; if (first == LIB_NONE && p[0].n) first = p[0].ids[0];
    note("play %u at %u of %s", first, ms, said(p, n, false)); pick_free(p, n); song(first); plays(); return 0;
}
void player_change_picks(pick_t *p, uint32_t n) { note("change %s", said(p, n, false)); pick_free(p, n); }
uint32_t queue_load(const char *p, uint32_t **ids) { (void)p; *ids = malloc(12); memcpy(*ids, (uint32_t[]){ 3, 2, 0 }, 12); return 3; }
void player_change_list(uint32_t *ids, uint32_t n) { note("change %s", list(ids, n)); free(ids); }
esp_err_t player_radio(const station_t *s) { note("radio %s", s->name); s_radio = true; s_id = LIB_NONE; const td_now_playing_t np = { .radio = true, .id = LIB_NONE }; td_post(TD_EVT_PLAYBACK_TRACK, &np, sizeof np); plays(); return 0; }
bool player_radio_on(void) { return s_radio; }
int media_probe(const char *p, media_info_t *mi) { (void)p; memset(mi, 0, sizeof *mi); return 0; }
bool player_can_start(void) { return s_speaker; }
uint32_t player_current_id(void) { return s_id; }
uint32_t player_position_ms(void) { return 5000; }
void player_pause(bool p) { note("player %s", p ? "pauses" : "goes on"); if (p) says(TD_PLAY_PAUSED); else plays(); }
void player_stop(void) { if (s_id != LIB_NONE || s_radio) { note("player stops"); says(TD_PLAY_STOPPED); } s_id = LIB_NONE; s_radio = false; }
void player_next(void) { note("next"); song((s_id + 1) % SONGS); }
void player_prev(void) { note("previous"); song((s_id + SONGS - 1) % SONGS); }
bool player_can_wind(void) { return s_id < SERVED; }
void player_seek(uint32_t ms) { note("seek %u", ms); }
void player_wind(int d) { note("wind %d", d); s_winds = d; }
int player_winding(void) { return s_winds; }

void player_cover(uint32_t id) { note("cover %u", id); }
void ui_set_last(uint32_t id, uint32_t ms) { note("tape in %u at %u", id, ms); }
void ui_set_last_station(const char *n, uint16_t fm) { (void)fm; note("station in %s", n); }
void ui_set_play_pos(uint32_t ms) { note("shows %u", ms); }

/* ---- library, server ---- */
uint32_t library_count(void) { return SONGS; }
bool library_has(uint32_t id) { return id < SONGS; }
bool library_get(uint32_t id, lib_track_t *t) { if (id >= SONGS) return false; *t = (lib_track_t){ .id = id, .served = id >= SERVED, .album = "Album" }; return true; }
bool library_is_at(uint32_t id, const char *path) { return id < SONGS && !strcmp(path, "/a/song.mp3"); }
const char *library_path(uint32_t id, char *out) { (void)id; return strcpy(out, "/a/song.mp3"); }
bool library_at(uint32_t pos, lib_track_t *t) { return library_get(pos, t); }
uint32_t library_pos_of(uint32_t id) { return id < SONGS ? id : LIB_NONE; }
bool library_in(uint32_t id) { return id < SONGS; }
int library_order(uint32_t a, uint32_t b) { return (a > b) - (a < b); }
bool library_served(uint32_t id) { return id >= SERVED && id < SONGS; }
static uint32_t s_far = LIB_NONE;                         /* only another Tape Deck has it */
bool library_lent(uint32_t id) { return id == s_far && id != LIB_NONE; }
bool extras_keep_words(uint32_t id, const char *t) { (void)t; note("keeps words %u", (unsigned)id); return true; }
const char *library_title(uint32_t id, char *out) { (void)id; return strcpy(out, "Title"); }
const char *library_text(uint32_t id, lib_text_t what) { (void)id; (void)what; return "/a/song.mp3"; }
void library_status(lib_status_t *o) { memset(o, 0, sizeof *o); }
bool sv_keep(uint32_t id) { note("keep %u", id); return true; }

/* ---- stations ---- */
static int s_saved; static station_t s_tuned;
static station_t station(int i) { station_t s = { 0 }; snprintf(s.name, sizeof s.name, "S%d", i); snprintf(s.url, sizeof s.url, "http://s%d", i); return s; }
int saved_count(void) { return s_saved; }
bool saved_get(int i, station_t *o) { if (i < 0 || i >= s_saved) return false; *o = station(i); return true; }
int saved_find(const station_t *s) { for (int i = 0; i < s_saved; i++) if (!strcmp(station(i).name, s->name)) return i; return -1; }
void radio_station(station_t *o) { *o = s_tuned; }
static void tune(int i) { s_tuned = station(i); event(TD_EVT_UI_TUNE, &s_tuned, sizeof s_tuned); }

/* ---- the recorder and what it records ---- */
static bool s_full, s_rec, s_rec_radio, s_rec_pause, s_phone, s_mic_there = true;
esp_err_t recorder_start(rec_input_t in, const wav_fmt_t *w, bool f) { (void)w; (void)f; note("record %s", in == REC_IN_RADIO ? "radio" : in == REC_IN_PHONE ? "phone" : "mic"); s_rec = true; s_rec_pause = false; s_rec_radio = in == REC_IN_RADIO; return 0; }
void recorder_pause(bool p) { note("tape %s", p ? "pauses" : "goes on"); s_rec_pause = p; }
bool recorder_is_paused(void) { return s_rec_pause; }
void recorder_stop(void) { if (s_rec) note("tape ends"); s_rec = s_rec_radio = s_rec_pause = false; }
uint32_t recorder_radio(void) { return s_rec_radio; }
bool recorder_full(void) { return s_full; }
void recorder_new_tape(void) { note("new tape"); }
void ui_phone_rests(bool r) { note(r ? "phone rests" : "phone goes on"); }
esp_err_t mic_start(mic_src_t from, uint32_t raw) { (void)from; (void)raw; note("mic on"); return s_mic_there ? 0 : -1; }
void mic_stop(void) { note("mic off"); }
wav_fmt_t mic_raw_format(void) { return (wav_fmt_t){ 0 }; }
static uint8_t s_inputs; void usb_mic_inputs(usb_inputs_t *o) { memset(o, 0, sizeof *o); o->channels = s_inputs; }
bool bt_sink_remote_next(void) { if (s_phone) note("phone next"); return s_phone; }
bool bt_sink_remote_prev(void) { if (s_phone) note("phone previous"); return s_phone; }
void bt_sink_remote_play_pause(void) { note("phone plays"); }

/* ---- speakers ---- */
bool spk_out_present(void) { return true; }
static bool s_known = true; bool bt_source_last(uint8_t b[6]) { memset(b, 7, 6); return s_known; }
static bool s_headset; bool bt_source_headset(uint8_t b[6], char *n, size_t c) { memset(b, 7, 6); if (n) snprintf(n, c, "Buds"); return s_headset; }
void ui_last_headset(const char *n) { note("headset %s;", n); }
static bool s_usb; bool usb_spk_ready(void) { return s_usb; }
int known_list(known_t o[KNOWN_MAX]) { const known_t k[] = { { { 9 }, KNOWN_PHONE, "Phone" }, { { 7 }, KNOWN_SPEAKER, "Boombox" }, { { 8 }, KNOWN_SPEAKER, "" } }; memcpy(o, k, sizeof k); return 3; }
void ui_pick_speaker(const td_peer_t *p, int n) { note("offers %d", n); for (int i = 0; i < n; i++) note("%s %d", p[i].name, p[i].bda[0]); }
esp_err_t bt_source_enable(void) { note("bluetooth on"); return 0; }
esp_err_t bt_source_connect(const uint8_t bda[6], bool picked) { note("connect %d %d", bda[0], picked); return 0; }

/* ---- what is seen and heard ---- */
static bool s_deck = true, s_slept;
bool ui_deck_visible(void) { return s_deck; }
bool ui_taping_visible(void) { return false; }
bool ui_speakers_open(void) { return true; }
void ui_show_find(void) { note("search"); s_deck = false; }
void ui_find_speaker(void) { note("finds a speaker"); s_deck = true; }
void ui_show_deck_anim(void) { note("deck shows"); s_deck = true; }
void ui_skipped(int by) { note("skip light %d", by); }
void ui_flash(const char *m) { note("says %s", m); }
void ui_heard(const char *m) { note("hears %s", m ? m : "nothing"); }
void ui_set_heard_words(lyrics_t *l, ui_find_t find, uint32_t ms) { (void)l; (void)find; note("room at %u", (unsigned)ms); }
void ui_set_nearby_places(const uint32_t *ms, int n, uint32_t heard) { (void)heard; note("may be at %u, %d places", ms[n - 1], n); }
void ui_set_nearby_at(uint32_t ms) { (void)ms; note("heard at"); }
void ui_set_nearby(const char *title, const char *artist, uint32_t id) { (void)title; (void)artist; (void)id; }
void ui_show_inputs(void) { note("inputs"); }
void ui_show_levels(void) { note("levels"); }
void ui_notice(const char *m) { if (m) note("says %s", m); }
void ui_set_taping(bool on, bool paused) { note("taping %d%s", on, paused ? " waits" : ""); }
bool power_enter(void) { return s_slept; }
int nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *n)
{
    (void)h; (void)n;
    if (strcmp(k, "external")) return -1;
    *(bool *)v = true;                      /* as it was left */
    return 0;
}
int nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t n) { (void)h; (void)n; if (!strcmp(k, "external")) note("keeps external %d", *(const bool *)v); return 0; }
#ifdef TD_AMP_MA12070P                      /* board/amp_pick.c has a test of its own */
static bool s_external, s_missing;
void amp_pick(bool external) { s_external = external; s_missing = false; note("external %d", external); }
bool amp_external(void) { return s_external; }
bool amp_missing(void) { return s_missing; }
#define HERE_2 1                            /* one more in the list */
#else
#define HERE_2 0
#endif
const esp_app_desc_t *esp_app_get_description(void) { static const esp_app_desc_t d = { "1", "", "" }; return &d; }
const char *esp_get_idf_version(void) { return ""; }

/* ---- tests ---- */
#define IS(s) OK(app_state_get() == (s))
static void stop(void)
{
    for (int i = 0; i < 4 && app_state_get() != DECK_STOPPED; i++) { s_deck = false; key(TD_KEY_STOP); }
    IS(DECK_STOPPED); s_deck = true; clear();
}
static void play(uint32_t id) { stop(); const uint32_t i = id; event(TD_EVT_UI_PLAY_TRACK, &i, sizeof i); IS(DECK_PLAYING); OK(s_id == id); s_deck = true; clear(); }
static bool silent(void) { return !did("skip light 1") && !did("skip light -1"); }

static void eject(void)
{
    stop(); s_deck = false; key(TD_KEY_REC); IS(DECK_REC_STANDBY); OK(s_deck);      /* REC over the search shows the deck */
    stop();
    key(TD_KEY_STOP); OK(did("search")); IS(DECK_SPEAKER_PICK);
    play(1); key(TD_KEY_STOP); IS(DECK_SPEAKER_PICK); OK(did("player stops") && !did("search"));
    key(TD_KEY_STOP); OK(did("search"));                     /* two presses after a song, not three */
    clear(); key(TD_KEY_STOP); IS(DECK_STOPPED); OK(!did("search"));      /* in the search it leaves */
}

/* what is shown on a stopped deck is what PLAY goes on with */
static void picks(const uint32_t *ids, uint32_t n, uint32_t first)
{
    td_list_req_t r = { .ids = malloc(n * 4), .n = n, .first = first };
    memcpy(r.ids, ids, n * 4); stop(); event(TD_EVT_UI_PLAY_LIST, &r, sizeof r); IS(DECK_PLAYING); s_deck = true;
}

/* the mix from the library: while it plays, what is put on it or taken off is heard, without PLAY */
static void mixes(td_event_id_t id, const uint32_t *ids, uint32_t n)
{
    td_list_req_t r = { .ids = malloc(n * 4 + 4), .n = n, .first = LIB_NONE, .mix = true };
    if (n) memcpy(r.ids, ids, n * 4);
    clear(); event(id, &r, sizeof r);
}
static void live_mix(void)
{
    stop(); s_deck = true;
    mixes(TD_EVT_UI_MIX, (uint32_t[]){ 3 }, 1); OK(!did("change") && !did("tape"));           /* another tape is in */
    /* the search screen: from a part of the song on, and on to another part of it */
    { td_list_req_t r = { .ids = malloc(8), .n = 2, .first = 2, .start_ms = 9000 }; r.ids[0] = 1; r.ids[1] = 2;
      stop(); clear(); event(TD_EVT_UI_PLAY_LIST, &r, sizeof r); OK(did("play 2 at 9000 of 1,2,")); IS(DECK_PLAYING);
      const uint32_t ms = 12000; clear(); event(TD_EVT_UI_SEEK, &ms, sizeof ms); OK(did("seek 12000")); IS(DECK_PLAYING); }
    mixes(TD_EVT_UI_PLAY_LIST, (uint32_t[]){ 1, 2 }, 2); OK(did("play 1 at 0 of 1,2,"));
    mixes(TD_EVT_UI_MIX, (uint32_t[]){ 1, 2, 3 }, 3); OK(did("change 1,2,3,") && did("tape 1,2,3,") && !did("play "));
    mixes(TD_EVT_UI_PLAY_LIST, (uint32_t[]){ 1, 2, 3 }, 3); OK(!did("play ")); IS(DECK_PLAYING);     /* it does already */
    key(TD_KEY_STOP); mixes(TD_EVT_UI_MIX, (uint32_t[]){ 1, 3 }, 2); clear(); key(TD_KEY_PLAY); OK(did("play 1 at 5000 of 1,3,"));
    mixes(TD_EVT_UI_MIX, NULL, 0); OK(!did("change") && !did("tape")); IS(DECK_PLAYING);        /* all put back: the tape goes on */
    mixes(TD_EVT_UI_MIX, (uint32_t[]){ 0 }, 1); OK(did("change 0,") && did("tape 0,"));     /* pulled out while another tape plays: the mix is the tape now, and what plays is heard to its end */
    mixes(TD_EVT_UI_MIX, (uint32_t[]){ 0, 1 }, 2); OK(did("change 0,1,"));
    mixes(TD_EVT_UI_MIX, NULL, 0); OK(!did("change")); IS(DECK_PLAYING);                         /* all put back: what plays goes on */
    picks((uint32_t[]){ 1, 6 }, 2, 1); mixes(TD_EVT_UI_MIX, (uint32_t[]){ 0, 2 }, 2); OK(did("change 0,2,") && did("tape 0,2,"));          /* an album plays: the mix takes its place */
    /* a tape from Tapes/ is played by its name, so that it is what the tape has then; a mix takes its place */
    { td_list_req_t r = { .ids = malloc(8), .n = 2, .first = 1 }; r.ids[0] = 1; r.ids[1] = 2; snprintf(r.tape, sizeof r.tape, "Summer");
      stop(); clear(); event(TD_EVT_UI_PLAY_LIST, &r, sizeof r); OK(did("play 1 at 0 of tape:Summer,") && did("tape tape:Summer,")); s_deck = true; }
    mixes(TD_EVT_UI_MIX, (uint32_t[]){ 0 }, 1); OK(did("change 0,") && did("tape 0,"));
    mixes(TD_EVT_UI_MIX, NULL, 0); OK(!did("change"));
    /* all of an artist on the mix: it goes as that, after the songs, and is heard while the mix plays */
    { td_list_req_t r = { .ids = malloc(8), .n = 1, .first = LIB_NONE, .mix = true, .picks = calloc(1, sizeof(pick_t)), .npicks = 1 }; r.ids[0] = 1;
      r.picks[0].by = PICK_ARTIST; r.picks[0].text = strdup("Adele");
      clear(); event(TD_EVT_UI_MIX, &r, sizeof r); OK(did("change 1,artist:Adele,")); }
    { td_list_req_t r = { .ids = malloc(8), .n = 0, .first = LIB_NONE, .mix = true, .picks = calloc(1, sizeof(pick_t)), .npicks = 1 };
      r.picks[0].by = PICK_ARTIST; r.picks[0].text = strdup("Adele");
      stop(); clear(); event(TD_EVT_UI_PLAY_LIST, &r, sizeof r); OK(did("of artist:Adele,") && did("tape artist:Adele,")); s_deck = true;
      td_list_req_t q = { .ids = malloc(8), .n = 1, .first = LIB_NONE, .mix = true, .picks = calloc(1, sizeof(pick_t)), .npicks = 1 }; q.ids[0] = 2;
      q.picks[0].by = PICK_ARTIST; q.picks[0].text = strdup("Adele");
      clear(); event(TD_EVT_UI_MIX, &q, sizeof q); OK(did("change 2,artist:Adele,")); }
}

static void left_off(void)
{
    OK(did("tape in 2 at 78000") && did("cover 2"));         /* from before it was switched off */
    clear(); key(TD_KEY_PLAY); OK(did("play 2 at 78000 of 3,2,0,"));      /* the tape as well */
    clear(); key(TD_KEY_STOP); OK(did("shows 5000")); key(TD_KEY_PLAY); OK(did("play 2 at 5000 of 3,2,0,"));
    picks((uint32_t[]){ 1, 6, 0 }, 3, 1); OK(did("tape 1,0,") && did("play 1 at 0 of 1,6,0,") && !did("deck shows"));             /* a mix; a server's aren't written down */
    clear(); key(TD_KEY_STOP); key(TD_KEY_PLAY); OK(did("play 1 at 5000 of 1,6,0,"));
    picks((uint32_t[]){ 5, 6 }, 2, LIB_NONE); OK(!did("tape ")); clear(); key(TD_KEY_STOP); key(TD_KEY_PLAY); OK(did("play 5 at 5000 of 5,6,"));
    play(SERVED + 1); key(TD_KEY_STOP); OK(did("shows 5000")); key(TD_KEY_PLAY); OK(did("play 5 at 5000"));      /* a server's too, not the last one on the card */
    clear(); event(TD_EVT_PLAYBACK_ENDED, NULL, 0); OK(did("shows 0")); player_stop(); run(); IS(DECK_SPEAKER_PICK);
    clear(); key(TD_KEY_PLAY); OK(did("play 5 at 0"));
    play(1); event(TD_EVT_PLAYBACK_ENDED, NULL, 0); player_stop(); run(); clear(); key(TD_KEY_PLAY); OK(did("play 1 at 0"));
    stop();
}

static void skipping(void)
{
    stop();
    key(TD_KEY_FF); key(TD_KEY_REW); OK(silent() && !did("next") && !did("previous"));
    play(1); key(TD_KEY_FF);  OK(did("next") && did("skip light 1"));
    clear(); key(TD_KEY_REW); OK(did("previous") && did("skip light -1"));
    key(TD_KEY_PAUSE); IS(DECK_PAUSED); clear(); key(TD_KEY_FF); OK(did("next"));
    /* a phone: only if there is one */
    stop(); set(TD_SET_REC_SOURCE, REC_SRC_PHONE); key(TD_KEY_REC); IS(DECK_REC_STANDBY); clear();
    key(TD_KEY_FF); OK(silent());
    s_phone = true; key(TD_KEY_FF); OK(did("phone next") && did("skip light 1"));
    clear(); key(TD_KEY_REW); OK(did("phone previous") && did("skip light -1")); s_phone = false;
    /* the speaker's own buttons skip as well, without the noise of a key */
    play(2); remote(TD_KEY_FF); OK(did("next") && did("skip light 1"));
}

static void winding(void)
{
    play(1); wind(1); OK(did("wind 1") && silent() && !did("next")); wind(0); OK(did("wind 0") && !did("next")); clear();
    key(TD_KEY_PAUSE); clear(); wind(-1); OK(did("wind -1")); wind(0);
    play(SERVED); wind(1); wind(-1); OK(!did("wind 1") && !did("wind -1") && silent() && !did("next")); wind(0);
    tune(0); clear(); wind(1); OK(!did("wind 1") && silent()); wind(0);
    stop(); wind(1); OK(!did("wind 1")); wind(0);
    /* the group leaves the card alone from the moment a phone is waited for until the tape is over */
    set(TD_SET_REC_SOURCE, REC_SRC_PHONE); clear(); key(TD_KEY_REC); IS(DECK_REC_STANDBY); OK(did("group rests"));
    event(TD_EVT_SINK_STREAM_STARTED, NULL, 0); IS(DECK_RECORDING); OK(!did("group is back")); key(TD_KEY_STOP); IS(DECK_STOPPED); OK(did("group is back")); stop();
    key(TD_KEY_REC); event(TD_EVT_SINK_STREAM_STARTED, NULL, 0); IS(DECK_RECORDING);
    s_phone = true; clear(); wind(1); wind(0); OK(!did("wind 1") && !did("phone next") && silent()); s_phone = false;
}

static void tapes(void)
{
    /* a microphone begins paused; PAUSE or REC starts it */
    static const td_key_t with[] = { TD_KEY_PAUSE, TD_KEY_REC };
    for (int i = 0; i < 2; i++) {
        stop(); set(TD_SET_REC_SOURCE, REC_SRC_MIC); clear();
        key(TD_KEY_REC); IS(DECK_REC_STANDBY); OK(did("mic on") && did("new tape") && !did("record mic"));
        key(with[i]); IS(DECK_RECORDING); OK(times("record mic") == 1);
        clear(); key(TD_KEY_PAUSE); IS(DECK_REC_PAUSED); OK(did("tape pauses"));
        key(TD_KEY_PAUSE); IS(DECK_RECORDING); OK(did("tape goes on") && !did("record mic"));
        clear(); s_phone = true; key(TD_KEY_FF); OK(silent() && !did("phone next")); s_phone = false;
        key(TD_KEY_STOP); IS(DECK_STOPPED); OK(did("tape ends") && did("mic off"));
    }
    /* PLAY over a recording is STOP, then PLAY: while it runs, while it is paused, and before it began */
    for (int i = 0; i < 3; i++) {
        play(1); stop(); key(TD_KEY_REC); if (i < 2) key(TD_KEY_PAUSE);
        if (i == 1) { key(TD_KEY_PAUSE); IS(DECK_REC_PAUSED); }
        clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(did("mic off") && strstr(s_log, "play ") && (i == 2 || did("tape ends")) && !did("tape goes on"));
    }
    /* LEVELS gets the microphone ready, and tapes nothing; without one the deck stays stopped. A phone has no level here */
    stop(); clear(); event(TD_EVT_UI_LEVELS, NULL, 0); IS(DECK_REC_STANDBY); OK(did("mic on") && !did("record mic"));
    event(TD_EVT_UI_LEVELS, NULL, 0); IS(DECK_REC_STANDBY); OK(did("levels") && !did("inputs")); stop();
    /* a USB microphone with several inputs has a fader for each */
    set(TD_SET_REC_SOURCE, REC_SRC_USB); s_inputs = 4; clear(); event(TD_EVT_UI_LEVELS, NULL, 0); IS(DECK_REC_STANDBY); OK(did("inputs") && !did("levels")); stop();
    s_inputs = 1; clear(); event(TD_EVT_UI_LEVELS, NULL, 0); OK(did("levels") && !did("inputs")); stop(); s_inputs = 0; set(TD_SET_REC_SOURCE, REC_SRC_MIC);
    s_mic_there = false; clear(); event(TD_EVT_UI_LEVELS, NULL, 0); IS(DECK_STOPPED); OK(did("says The microphones didn't start")); s_mic_there = true;
    /* voice mode: each microphone its own, a headset from the start */
    OK(!app_mic_voice()); set(TD_SET_REC_SOURCE, REC_SRC_BT); OK(app_mic_voice()); set(TD_SET_REC_SOURCE, REC_SRC_MIC);
    set(TD_SET_MIC_VOICE, 1); OK(app_mic_voice()); set(TD_SET_REC_SOURCE, REC_SRC_PHONE); OK(!app_mic_voice());
    event(TD_EVT_UI_LEVELS, NULL, 0); IS(DECK_STOPPED);
    set(TD_SET_REC_SOURCE, REC_SRC_MIC); OK(app_mic_voice()); set(TD_SET_MIC_VOICE, 0); OK(!app_mic_voice());
    s_mic_there = false; clear(); key(TD_KEY_REC); IS(DECK_STOPPED); OK(did("says The microphones didn't start")); s_mic_there = true;
    /* a phone's tape starts with its music: PAUSE has nothing to start, PLAY asks the phone */
    stop(); set(TD_SET_REC_SOURCE, REC_SRC_PHONE); key(TD_KEY_REC); IS(DECK_REC_STANDBY); clear();
    key(TD_KEY_PAUSE); IS(DECK_REC_STANDBY); OK(!did("phone plays"));
    key(TD_KEY_PLAY); IS(DECK_REC_STANDBY); OK(did("phone plays"));
    event(TD_EVT_SINK_STREAM_STARTED, NULL, 0); IS(DECK_RECORDING); OK(did("record phone"));
    /* paused on the phone: the tape stays, and only the light says it */
    clear(); event(TD_EVT_SINK_STREAM_SUSPENDED, NULL, 0); IS(DECK_RECORDING); OK(did("phone rests") && !did("tape"));
    clear(); event(TD_EVT_SINK_STREAM_STARTED, NULL, 0); IS(DECK_RECORDING); OK(did("phone goes on") && !did("record phone") && !did("tape"));
}

/* REC while something plays */
static void rec_in_play(void)
{
    stop(); set(TD_SET_REC_SOURCE, REC_SRC_MIC);
    for (uint32_t id = 1; id <= SERVED; id += SERVED - 1) {
        play(id); key(TD_KEY_REC); IS(DECK_REC_STANDBY); OK(did("player stops") && did("mic on") && !did("record mic"));
        s_full = true; play(id); key(TD_KEY_REC); IS(DECK_PLAYING); OK(!did("player stops")); s_full = false;      /* no room: the song plays on */
    }
}

static void radio(void)
{
    stop(); s_saved = 0; tune(0); IS(DECK_PLAYING); OK(did("radio S0") && !did("record radio")); clear();
    key(TD_KEY_FF); OK(silent() && !did("radio S0"));         /* no other one is saved */
    s_saved = 3; key(TD_KEY_FF); OK(did("radio S1") && did("skip light 1"));
    s_tuned = station(0); clear(); key(TD_KEY_REW); OK(did("radio S2") && did("skip light -1"));
    /* one press of REC tapes it, and it is heard on */
    clear(); key(TD_KEY_REC); IS(DECK_PLAYING); OK(did("record radio") && did("taping 1") && !did("player stops"));
    clear(); key(TD_KEY_PAUSE); IS(DECK_PLAYING); OK(did("tape pauses") && did("taping 1 waits") && !did("player pauses"));
    key(TD_KEY_REC); OK(did("tape goes on") && did("taping 1") && !did("record radio"));
    clear(); key(TD_KEY_STOP); IS(DECK_PLAYING); OK(did("tape ends") && did("taping 0") && !did("player stops"));
    key(TD_KEY_REC); clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(did("tape ends") && did("taping 0") && !did("player pauses"));         /* the radio plays on */
    clear(); key(TD_KEY_PAUSE); IS(DECK_PAUSED); OK(did("player pauses"));
    key(TD_KEY_STOP); IS(DECK_SPEAKER_PICK); OK(did("player stops"));
    /* PLAY goes on with what was on last, from either kind of stop, and after a restart */
    clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(did("radio S2") && !strstr(s_log, "play "));
    stop(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(did("radio S2")); s_deck = true;
    key(TD_KEY_FF); stop(); key(TD_KEY_PLAY); OK(did("radio S1"));
    station_t st; OK(app_station_get(&st) && !strcmp(st.name, "S1"));
    play(2); OK(!app_station_get(&st)); key(TD_KEY_STOP); clear(); key(TD_KEY_PLAY); OK(did("play 2 at 5000") && !strstr(s_log, "radio"));
    stop();
}

/* songs of a music server that are really listened to are copied, if so set */
static void keeping(void)
{
    set(TD_SET_KEEP_SERVED, 0); play(5); at(29000); at(31000); at(60000); OK(!strstr(s_log, "keep"));
    set(TD_SET_KEEP_SERVED, 1); OK(app_settings()->keep_served);
    OK(!app_settings()->others_play); set(TD_SET_GROUP_ONLY, 0); OK(app_settings()->others_play); set(TD_SET_GROUP_ONLY, 1); OK(!app_settings()->others_play);
    play(5); at(1000); at(29999); OK(!strstr(s_log, "keep"));
    at(30000); OK(times("keep 5") == 1); at(31000); at(90000); OK(times("keep 5") == 1);
    /* the next one: only after its own 30 s; one skipped over never */
    clear(); key(TD_KEY_FF); at(12000); key(TD_KEY_FF); at(1000); OK(!strstr(s_log, "keep"));
    at(30500); OK(times("keep 7") == 1 && !did("keep 6"));
    /* a position from the song before, that comes when the player has gone on */
    play(5); { const uint32_t ms = 30000; td_post(TD_EVT_PLAYBACK_POS, &ms, sizeof ms); player_next(); run(); } OK(!did("keep 6") && times("keep 5") == 1);
    at(30000); OK(times("keep 6") == 1);
    play(5); at(20000); tune(0); at(40000); OK(!strstr(s_log, "keep"));                    /* the radio */
    play(1); at(40000); OK(!strstr(s_log, "keep"));                                       /* on the card already */
    s_full = true; play(5); at(40000); OK(!strstr(s_log, "keep")); s_full = false;
    set(TD_SET_KEEP_SERVED, 0); play(5); at(40000); set(TD_SET_KEEP_SERVED, 1); at(41000); OK(times("keep 5") == 1);      /* set while it plays */
}

static void speakers(void)
{
    const td_peer_t here = { .name = "This device" };
    stop(); event(TD_EVT_UI_SPEAKERS, NULL, 0); OK(did(HERE_2 ? "offers 4" : "offers 3"));                         /* on a stopped deck as well */
    clear(); event(TD_EVT_UI_CONNECT_SPEAKER, &here, sizeof here); IS(DECK_SPEAKER_PICK); OK(app_settings()->output == OUT_BOARD && !strstr(s_log, "play "));
    play(1); set(TD_SET_REC_SOURCE, REC_SRC_USB); IS(DECK_PLAYING); OK(!did("player stops") && app_settings()->rec_source == REC_SRC_USB); clear();       /* for the next REC */
    event(TD_EVT_UI_SPEAKERS, NULL, 0); OK(did(HERE_2 ? "offers 4" : "offers 3") && did("This device 0") && did("Boombox 7") && did("Speaker 8"));
    clear(); const td_peer_t p = { .bda = { 7 }, .name = "Boombox" };
    event(TD_EVT_UI_CONNECT_SPEAKER, &p, sizeof p); IS(DECK_PLAYING); OK(did("connect 7 1") && !did("player stops"));       /* the song goes on there */
    /* once a new one is connected the deck is there, where one asked for it */
    clear(); s_deck = true; event(TD_EVT_UI_FIND_SPEAKER, NULL, 0); OK(did("finds a speaker") && s_deck); event(TD_EVT_SPEAKER_CONNECTED, &p, sizeof p); OK(s_deck);
    /* PLAY plays, and opens nothing: on the deck itself if no Bluetooth speaker was ever picked, else it waits for that one */
    stop(); app_settings()->output = OUT_BT; s_known = false; clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(app_settings()->output == OUT_BOARD && !did("search")); s_known = true;
    stop(); app_settings()->output = OUT_BT; s_speaker = false; clear(); key(TD_KEY_PLAY); IS(DECK_PAUSED); OK(app_settings()->output == OUT_BT && !did("search")); s_speaker = true;
    /* a headset is a source once it said it has a microphone, and no more when it is forgotten */
    stop(); s_headset = true; clear(); event(TD_EVT_SPEAKER_MIC, NULL, 0); OK(did("headset Buds;")); set(TD_SET_REC_SOURCE, REC_SRC_BT); OK(app_settings()->rec_source == REC_SRC_BT);
    s_headset = false; clear(); const uint8_t lost[6] = { 9 }; event(TD_EVT_UI_FORGET, lost, 6); OK(did("headset ;") && app_settings()->rec_source == REC_SRC_MIC);
    /* forgotten: the same */
    stop(); s_known = false; const uint8_t gone[6] = { 7 }; event(TD_EVT_UI_FORGET, gone, 6); OK(app_settings()->output == OUT_BOARD); s_known = true;
    /* Bluetooth may have gone off in a pause: going on with the music has it on again, but only for a speaker that is there over it */
    play(1); key(TD_KEY_PAUSE); IS(DECK_PAUSED); clear(); key(TD_KEY_PLAY); OK(!did("bluetooth on"));
    key(TD_KEY_PAUSE); IS(DECK_PAUSED); app_settings()->output = OUT_BT; clear(); key(TD_KEY_PLAY); OK(did("bluetooth on")); stop(); app_settings()->output = OUT_BOARD;
    play(1); app_settings()->output = OUT_BT; s_known = false; event(TD_EVT_UI_FORGET, gone, 6); IS(DECK_PLAYING); OK(app_settings()->output == OUT_BOARD); s_known = true;      /* while it plays */
    /* the first one ever picked doesn't answer: back to the deck itself. One that was there before is waited for */
    const td_spk_gone_t no = TD_SPK_NO_ANSWER;
    stop(); s_known = false; event(TD_EVT_UI_CONNECT_SPEAKER, &p, sizeof p); OK(app_settings()->output == OUT_BT); event(TD_EVT_SPEAKER_DISCONNECTED, &no, sizeof no); OK(app_settings()->output == OUT_BOARD);
    s_known = true; event(TD_EVT_UI_CONNECT_SPEAKER, &p, sizeof p); event(TD_EVT_SPEAKER_DISCONNECTED, &no, sizeof no); OK(app_settings()->output == OUT_BT); stop(); app_settings()->output = OUT_BOARD;
    stop(); set(TD_SET_REC_SOURCE, REC_SRC_MIC); key(TD_KEY_REC); clear();
    event(TD_EVT_UI_SPEAKERS, NULL, 0); event(TD_EVT_UI_FIND_SPEAKER, NULL, 0); IS(DECK_REC_STANDBY); OK(!s_log[0]);
}

#ifdef TD_AMP_MA12070P
/* the board's own speaker, or others on an amplifier */
static void external(void)
{
    const td_peer_t in = { .name = "This device" }, ex = { .bda = { 0, 0, 0, 0, 0, 2 }, .name = "External speakers" }, p = { .bda = { 7 }, .name = "Boombox" };
    stop(); event(TD_EVT_UI_CONNECT_SPEAKER, &in, sizeof in); OK(!s_external && app_settings()->output == OUT_BOARD);
    play(1); IS(DECK_PLAYING); clear();
    event(TD_EVT_UI_CONNECT_SPEAKER, &ex, sizeof ex); IS(DECK_PLAYING); OK(s_external && app_settings()->output == OUT_BOARD && did("keeps external 1") && did("says Playing on the external speakers") && !did("player stops"));
    clear(); event(TD_EVT_UI_CONNECT_SPEAKER, &ex, sizeof ex); OK(did("external 1") && !did("keeps external"));       /* once more: asked again, nothing new to keep */
    clear(); s_missing = true; event(TD_EVT_AMP, NULL, 0); OK(did("says The external speakers don't answer: playing on the internal one")); IS(DECK_PLAYING); OK(s_external);
    clear(); s_missing = false; event(TD_EVT_AMP, NULL, 0); OK(!did("says"));
    /* Bluetooth in between: which of the two it was stays */
    event(TD_EVT_UI_CONNECT_SPEAKER, &p, sizeof p); OK(app_settings()->output == OUT_BT && s_external);
    clear(); event(TD_EVT_UI_CONNECT_SPEAKER, &in, sizeof in); OK(!s_external && app_settings()->output == OUT_BOARD && did("keeps external 0")); stop();
}
#endif

/* new firmware: only on a deck that does nothing, which then restarts and in the meantime has dead keys */
static up_state_t s_up; static bool s_jobs, s_copying;
void update_check(void) { note("looks for firmware"); }
void update_install(void) { note("installs"); }
void update_info(up_info_t *o) { memset(o, 0, sizeof *o); o->state = s_up; }
bool update_installing(void) { return s_up == UP_INSTALLING || s_up == UP_READY; }
const char *update_version(void) { return "1"; }
void group_rest(bool rest) { static bool was; if (was != rest) note(rest ? "group rests" : "group is back"); was = rest; }
void ui_update_changed(const char *why) { if (why) note("not now"); }
bool jobs_busy(void) { return s_jobs; }
static uint32_t s_wanted; void listener_want(uint32_t id); void listener_want(uint32_t id) { s_wanted = id; }
void sv_get_info(get_info_t *o) { memset(o, 0, sizeof *o); o->busy = s_copying; }
void esp_restart(void) { note("restart"); }
/* a song in the room */
static art_status_t s_art; static bool s_saves;
bool art_save(int i, const char *song, bool alone) { (void)i; (void)song; note("saves art %s", alone ? "alone" : "for all"); return s_saves; }
void extras_found(uint32_t id, bool words) { note("passes on %s %u", words ? "lyrics" : "art", id); }
void art_status(art_status_t *o) { *o = s_art; }
void ui_set_find_art(ui_find_t f) { note("art %d", (int)f); }
static void nearby(void)
{
    if (app_state_get() != DECK_STOPPED) key(TD_KEY_STOP);
    IS(DECK_STOPPED);
    uint32_t id = 0;
    clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(did("hears Heard nearby:  by "));
    /* where in it: 41 s, half a second ago */
    td_nearby_at_t at = { .id = 0, .ms = 41000, .when = (uint32_t)-500 };
    { td_nearby_places_t p = { .when = (uint32_t)-500, .n = 2, .ms = { 41000, 90000 } }; clear(); event(TD_EVT_NEARBY_PLACES, &p, sizeof p); OK(did("may be at 90500, 2 places")); }
    clear(); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(did("room at 41500"));
    id = LIB_NONE; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(did("hears nothing"));
    clear(); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(!did("room at"));                  /* it is over */
    /* PLAY goes on with the tape that is in, not with that song; while something plays it doesn't matter */
    /* the search for its cover ends while it is heard; and just after PLAY, before the listener has said that it is over */
    s_art = (art_status_t){ .state = ART_DONE, .id = 2 };
    play(1); stop(); id = 2; event(TD_EVT_NEARBY, &id, sizeof id); clear(); event(TD_EVT_ART, NULL, 0); OK(strstr(s_log, "art "));
    key(TD_KEY_PLAY); clear(); event(TD_EVT_ART, NULL, 0); OK(!strstr(s_log, "art "));
    s_art = (art_status_t){ 0 }; id = LIB_NONE; event(TD_EVT_NEARBY, &id, sizeof id); stop();
    play(1); stop(); id = 2; event(TD_EVT_NEARBY, &id, sizeof id); clear(); key(TD_KEY_PLAY); OK(strstr(s_log, "play 1 at") && !strstr(s_log, "play 2"));
    clear(); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(!did("room at"));
    id = LIB_NONE; event(TD_EVT_NEARBY, &id, sizeof id); stop();
}

/* what the song on a stopped tape lacks can be looked for */
static bool s_album; static words_state_t s_words; static const char *s_wpath;
bool net_on(void) { return true; }
bool net_known(void) { return true; }
bool library_own_folder(uint32_t id, bool *artists) { (void)id; if (artists) *artists = false; return s_album; }
uint32_t library_album_next(uint32_t id, uint32_t from) { return from <= id ? id : from <= 3 ? 3 : LIB_NONE; }
void ui_set_find(ui_find_t f) { note("words %d", (int)f); }
void ui_show_lyrics(void) { note("shows words"); }
void ui_pop_words(lyrics_t *l, const char *title, const char *artist, uint32_t ms, bool open) { (void)l; (void)title; (void)artist; note(open ? "words open at %u" : "words go on at %u", (unsigned)ms); }
void ui_pop_words_over(void) { note("words close"); }
static bool s_beside; bool lyrics_load(const char *song, lyrics_t *l) { (void)song; memset(l, 0, sizeof *l); l->timed = s_beside; return s_beside; }
void art_find(uint32_t id, const char *album, const char *artist) { (void)album; (void)artist; note("looks for art %u", id); }
static bool s_words_wait;
void words_find(const char *path, bool keep, const lf_song_t *s, bool wait) { (void)path; (void)keep; (void)s; s_words_wait = wait; note("looks for words"); }
void words_no_wait(void) { s_words_wait = false; }
words_state_t words_take(char *path, size_t cap, char **text) { snprintf(path, cap, "%s", s_wpath); *text = s_words == WORDS_FOUND ? "x" : NULL; return s_words; }
bool lyrics_parse(char *t, lyrics_t *l) { (void)t; memset(l, 0, sizeof *l); l->timed = true; return true; }
static void comes_to_rest(void) { clear(); for (int i = 0; i < 3 && app_state_get() != DECK_STOPPED; i++) key(TD_KEY_STOP); IS(DECK_STOPPED); }      /* stop() clears the log */
static void resting_tape(void)
{
    s_album = true;
    play(1); comes_to_rest(); OK(times("words 1") == 1 && times("art 1") == 1);
    clear(); event(TD_EVT_JOBS, &(td_job_ev_t){ 0 }, sizeof(td_job_ev_t)); OK(!strstr(s_log, "words ") && !strstr(s_log, "art "));       /* said once */
    uint32_t id = 1;
    clear(); event(TD_EVT_UI_FIND_ART, &id, sizeof id); OK(did("looks for art 1") && did("art 2"));
    s_art = (art_status_t){ .state = ART_DONE, .id = 1 }; clear(); event(TD_EVT_ART, NULL, 0); OK(did("art 0")); s_art = (art_status_t){ 0 };
    clear(); event(TD_EVT_UI_FIND_WORDS, &id, sizeof id); OK(did("looks for words") && did("words 2") && !s_words_wait);
    s_wpath = "/a/song.mp3"; s_words = WORDS_NONE; clear(); event(TD_EVT_WORDS, NULL, 0); OK(did("words 1"));
    s_words = WORDS_FOUND; clear(); event(TD_EVT_WORDS, NULL, 0); OK(did("words 0") && did("shows words"));
    s_wpath = "/a/other.mp3"; clear(); event(TD_EVT_WORDS, NULL, 0); OK(!strstr(s_log, "words "));                       /* not for this one */
    s_words = WORDS_IDLE;
    /* found: for the folder if it is one album's, else for each song of the album there (1 and 3) */
    s_art = (art_status_t){ .state = ART_DONE, .id = 1, .n = 1, .sure = true }; s_saves = true;
    clear(); event(TD_EVT_ART, NULL, 0); OK(times("saves art for all") == 1 && !strstr(s_log, "alone") && times("passes on art 1") == 1 && !did("passes on art 3"));
    s_album = false; clear(); event(TD_EVT_ART, NULL, 0); OK(times("saves art alone") == 2 && !strstr(s_log, "for all") && times("passes on art 1") == 1 && times("passes on art 3") == 1);
    s_saves = false; clear(); event(TD_EVT_ART, NULL, 0); OK(times("saves art alone") == 1 && !strstr(s_log, "passes on")); s_art = (art_status_t){ 0 };
    clear(); event(TD_EVT_UI_FIND_ART, &id, sizeof id); OK(did("looks for art 1")); s_album = true;
    /* a song from the room takes its place for a while */
    id = 2; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(!did("words 1"));
    id = LIB_NONE; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(did("words 1") && did("art 1"));
    /* its words are looked for as soon as it has a name, and once its place is known a window with them opens; when it is over it closes. None: nobody is told */
    { td_nearby_at_t at = { .id = 2, .ms = 41000 };
      for (int paused = 0; paused < 2; paused++) {
        if (paused) { play(1); key(TD_KEY_PAUSE); IS(DECK_PAUSED); }
        id = 2; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(times("looks for words") == 1 && !did("words open") && s_words_wait);
        s_wpath = "/a/song.mp3"; s_words = WORDS_NONE; clear(); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(!did("words open") && !did("looks for words")); clear(); event(TD_EVT_WORDS, NULL, 0); OK(!strstr(s_log, "No timed"));
        s_words = WORDS_FOUND; clear(); event(TD_EVT_WORDS, NULL, 0); OK(times("words open at 41000") == 1); s_words = WORDS_IDLE;
        clear(); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(!did("words open"));      /* once for each song */
        id = LIB_NONE; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(did("words close"));
        s_beside = true; id = 2; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(!did("looks for words") && !did("words open")); event(TD_EVT_NEARBY_AT, &at, sizeof at); OK(did("words open at 41000"));      /* they were here */
        id = LIB_NONE; clear(); event(TD_EVT_NEARBY, &id, sizeof id); OK(did("words close")); s_beside = false;
      }
      play(1); stop(); }
    /* one from the room that only another Tape Deck has: found, and kept without a file */
    td_nearby_at_t at = { .id = 5, .ms = 41000 };
    for (s_far = LIB_NONE;; s_far = 5) {
        id = 5; event(TD_EVT_NEARBY, &id, sizeof id); event(TD_EVT_NEARBY_AT, &at, sizeof at);
        clear(); event(TD_EVT_UI_FIND_WORDS, &id, sizeof id); OK(did("looks for words") == (s_far == 5));
        clear(); event(TD_EVT_UI_FIND_ART, &id, sizeof id); OK(did("looks for art 5") == (s_far == 5));
        s_wpath = "/a/song.mp3"; s_words = WORDS_FOUND; clear(); event(TD_EVT_WORDS, NULL, 0); OK(did("keeps words 5") == (s_far == 5)); s_words = WORDS_IDLE;
        id = LIB_NONE; event(TD_EVT_NEARBY, &id, sizeof id);
        if (s_far == 5) break;
    }
    s_far = LIB_NONE;
    /* one on a server, and a new tape: nothing */
    play(SERVED); comes_to_rest(); OK(did("words 0") && did("art 0"));
    play(1); stop(); set(TD_SET_REC_SOURCE, REC_SRC_MIC); key(TD_KEY_REC); key(TD_KEY_PAUSE); IS(DECK_RECORDING); comes_to_rest(); OK(!strstr(s_log, "words ") && !strstr(s_log, "art "));
    stop(); s_album = false;
}

static void firmware(void)
{
    static const bool look = false, install = true;
    play(1); clear(); event(TD_EVT_UI_UPDATE, &look, 1); IS(DECK_PLAYING); OK(did("looks for firmware") && !did("player stops"));
    clear(); event(TD_EVT_UI_UPDATE, &install, 1); IS(DECK_STOPPED); OK(did("player stops") && did("installs"));
    stop(); set(TD_SET_REC_SOURCE, REC_SRC_MIC); key(TD_KEY_REC); clear(); event(TD_EVT_UI_UPDATE, &install, 1); OK(did("not now") && !did("installs"));
    stop(); s_jobs = true; clear(); event(TD_EVT_UI_UPDATE, &install, 1); OK(did("not now") && !did("installs")); s_jobs = false;
    s_copying = true; clear(); event(TD_EVT_UI_UPDATE, &install, 1); OK(did("not now") && !did("installs")); s_copying = false;
    clear(); event(TD_EVT_UI_UPDATE, &install, 1); OK(did("installs"));
    s_up = UP_INSTALLING; clear(); event(TD_EVT_UPDATE, NULL, 0); key(TD_KEY_REC); key(TD_KEY_PLAY); IS(DECK_STOPPED); OK(!did("restart") && !did("mic on") && !strstr(s_log, "play ") && did("group rests"));
    {                                                        /* a PLAY from before, whose songs took their time to be found */
        uint32_t *ids = malloc(2 * sizeof *ids); ids[0] = 1; ids[1] = 2;
        const td_list_req_t late = { .ids = ids, .n = 2, .first = UINT32_MAX };
        const uint32_t one = 1;
        clear(); event(TD_EVT_UI_PLAY_LIST, &late, sizeof late); IS(DECK_STOPPED); OK(!strstr(s_log, "play"));
        event(TD_EVT_UI_PLAY_TRACK, &one, sizeof one); IS(DECK_STOPPED); OK(!strstr(s_log, "play"));
    }
    s_up = UP_FAILED; clear(); event(TD_EVT_UPDATE, NULL, 0); OK(!did("restart") && did("group is back")); key(TD_KEY_REC); IS(DECK_REC_STANDBY); stop();
    s_up = UP_READY; clear(); event(TD_EVT_UPDATE, NULL, 0); OK(times("restart") == 1); s_up = UP_IDLE;
}

static void others(void)
{
    /* the speaker's STOP is a pause; it doesn't eject */
    play(1); remote(TD_KEY_STOP); IS(DECK_PAUSED); OK(did("player pauses") && !did("player stops") && !did("search"));
    clear(); remote(TD_KEY_STOP); IS(DECK_PAUSED); OK(!did("player goes on"));
    remote(TD_KEY_PLAY); IS(DECK_PLAYING);
    /* PLAY is no toggle: while it plays it does nothing, paused it goes on. A board's one button does both */
    clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(!did("player pauses") && !strstr(s_log, "play "));
    key(TD_KEY_PAUSE); IS(DECK_PAUSED); clear(); key(TD_KEY_PLAY); IS(DECK_PLAYING); OK(did("player goes on"));
    clear(); key(TD_KEY_TOGGLE); IS(DECK_PAUSED); OK(did("player pauses")); key(TD_KEY_TOGGLE); IS(DECK_PLAYING);
    /* the press that wakes the deck does nothing else */
    clear(); s_slept = true; key(TD_KEY_STOP); s_slept = false; IS(DECK_PLAYING); OK(!s_log[0]);
}

/* a soundscape is saved as a file with the settings in it, and played if that was asked; a second one doesn't replace the first */
static char s_added[256];
uint32_t library_add(const char *p) { snprintf(s_added, sizeof s_added, "%s", p); return 4; }
static void soundscapes(void)
{
    stop(); clear();
    td_scape_t s = { .play = true, .sc = { .scene = SCENE_RAIN, .title = "Rain: 49 days", .seconds = SCAPE_LONGEST, .given = 1u << RAIN_RAIN } };
    s.sc.from[RAIN_RAIN] = s.sc.to[RAIN_RAIN] = 0.25f;
    event(TD_EVT_UI_SCAPE, &s, sizeof s); IS(DECK_PLAYING); OK(s_id == 4);
    char first[256], t[600]; snprintf(first, sizeof first, "%s", s_added);
    FILE *f = fopen(first, "rb"); OK(f); if (!f) return;
    const size_t n = fread(t, 1, sizeof t, f); fclose(f);
    scape_t b; OK(scape_parse(t, n, &b) && b.scene == SCENE_RAIN && b.seconds == SCAPE_LONGEST && !strcmp(b.title, "Rain: 49 days") && b.from[RAIN_RAIN] == 0.25f);
    s.play = false; stop(); clear(); event(TD_EVT_UI_SCAPE, &s, sizeof s); OK(strcmp(first, s_added) && !did("play ")); IS(DECK_STOPPED);
    remove(first); remove(s_added);
}

/* Without its card it has nothing to say to the others, and can't write down what they say. The last one: only a new start ends it */
static void card_gone(void)
{
    stop(); event(TD_EVT_UPDATE, NULL, 0); clear();          /* firmware() left it with an update that was ready, for which it rests as well */
    event(TD_EVT_SD_REMOVED, NULL, 0); IS(DECK_STOPPED); OK(did("group rests"));
    clear(); key(TD_KEY_STOP); OK(!did("group is back"));
}

int main(void)
{
    app_state_init();
    app_resume_set(2, 78000);
    app_controller_init();
    for (int i = 0; i < 2000 && !run(); i++) usleep(1000);    /* the card has been looked through */
    left_off();
    live_mix();
    eject();
    nearby();
    resting_tape();
    skipping();
    winding();
    tapes();
    rec_in_play();
    radio();
    keeping();
    speakers();
    others();
#ifdef TD_AMP_MA12070P
    external();
#endif
    firmware();
    soundscapes();
    card_gone();
    if (!s_bad) puts("test_controller OK");
    return s_bad != 0;
}
