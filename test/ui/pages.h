#pragma once
/*
 * All of the deck's pages on a computer, over a small card with real files: the library, tapes, history, labels, lyrics and
 * station lists are the deck's own code. Pretended are Bluetooth, Wi-Fi, the player, the recorder and the workbench: a test sets
 * what they say, and looks at what was posted to them.
 */
#include "net/group.h"
#include "net/near.h"
#include "net/share.h"
#include "screen.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/clock.h"
#include "app/update.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "board/board.h"
#include "bt/bt_known.h"
#include "lib/history.h"
#include "lib/labels.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "lib/thumbs.h"
#include "net/net_wifi.h"
#include "play/play_queue.h"
#include "play/player.h"
#include "radio/directory.h"
#include "radio/radio.h"
#include "audiofiles/ogg_opus_writer.h"
#include "rec/rec_files.h"
#include "rec/recorder.h"
#include "ui/ui.h"
#include "ui/ui_details.h"
#include "ui/ui_devices.h"
#include "ui/ui_name.h"
#include "ui/ui_wifi.h"
#include "work/jobs.h"
#include <sys/stat.h>
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

/* ---- what was asked of the deck ---- */
static int s_last = -1;                                      /* the last event, and what came with it */
static _Alignas(16) uint8_t s_with[2048];
#define WITH(type) ((const type *)(const void *)s_with)
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    NEED(n <= sizeof s_with);
    if (s_last == TD_EVT_UI_PLAY_LIST || s_last == TD_EVT_UI_SAVE_LIST) free(WITH(td_list_req_t)->ids);
    memset(s_with, 0, sizeof s_with);
    if (d) memcpy(s_with, d, n);
    s_last = (int)id;
    return ESP_OK;
}
void td_wind(int dir) { const int8_t d = (int8_t)dir; td_post(TD_EVT_WIND, &d, sizeof d); }
void td_key(td_key_t k, bool held) { const td_key_event_t e = { k, held }; td_post(TD_EVT_KEY, &e, sizeof e); }
static bool quiet(void) { return s_last == -1; }             /* nothing, since the last posted() */
static bool posted(int id) { const bool y = s_last == id; s_last = -1; return y; }

static up_info_t s_up;
void        update_info(up_info_t *o) { *o = s_up; }
const char *update_version(void)      { return "2026-12-22 20:15 f36dfe3"; }

/* ---- the deck ---- */
static deck_settings_t s_cfg = { .history = true, .opus_bitrate_kbps = 160, .usb_khz = 48 };
static deck_state_t s_state = DECK_STOPPED;
static bool s_clock = true, s_zone, s_on_battery;
static wav_fmt_t s_raw;
deck_settings_t *app_settings(void) { return &s_cfg; }
deck_state_t app_state_get(void)    { return s_state; }
bool        app_mic_voice(void)     { return s_cfg.voice[s_cfg.rec_source]; }
bool        app_mic_raw(void)       { return s_cfg.rec_source == REC_SRC_USB && s_cfg.mic_to; }
bool        app_mic_wav(void)       { return s_cfg.rec_source != REC_SRC_PHONE && s_cfg.mic_to; }
const char *app_mic_file(void)      { return s_cfg.mic_to == MIC_TO_FLAC ? "FLAC" : s_cfg.mic_to ? "WAV" : "Opus"; }
wav_fmt_t   mic_raw_format(void)    { return s_raw; }
bool        clock_is_set(void)      { return s_clock; }
bool        clock_zone_known(void)  { return s_zone; }
static const zone_t *s_picked;
static bool s_greenwich;
const zone_t *clock_picked(void)    { return s_picked; }
bool        clock_greenwich(int64_t *u) { *u = 1798000000; return s_greenwich; }      /* 2026-12-23 04:26 */
void        clock_text(char *o, size_t n) { snprintf(o, n, "Wed Nov 25 2026, 10:00 AM"); }
bool        board_battery_read(board_battery_t *b) { *b = (board_battery_t){ .percent = 84, .on_battery = s_on_battery }; return true; }
static group_info_t s_group; static bool s_scanned;
void        group_info(group_info_t *o) { *o = s_group; }
static bool s_board, s_naps;                                     /* this one is a board; its Wi-Fi is off to save the battery */
static near_state_t s_add; static int s_pair_s; static bool s_own, s_qr, s_near_look; static wake_ask_t s_near_ask; static void (*s_near_then)(bool);
bool        near_board(void) { return s_board; }
void        near_pair(bool on) { s_pair_s = on ? 118 : 0; }
int         near_pair_s(void) { return s_pair_s; }
void        near_pair_code(char out[SHARE_CODE]) { strcpy(out, "ABCD-EFGH-JKMN-PQRS"); }
void        near_look(bool on) { s_near_look = on; }
near_state_t near_state(void) { return s_add; }
void        near_ask(wake_ask_t w, uint8_t minutes, bool only, void (*then)(bool)) { (void)minutes; (void)only; s_near_ask = w; s_near_then = then; }
bool        group_key(uint8_t key[SEAL_KEY], char me[40]) { memset(key, 7, SEAL_KEY); strcpy(me, "deck-3f2a"); return s_group.state != GROUP_NONE; }
void        group_awake(uint32_t s) { (void)s; }
bool        group_naps(void) { return s_naps; }
void        net_own(bool on, bool by_hand) { (void)by_hand; s_own = on; }
bool        net_is_on(bool *own) { *own = s_own; return s_own || s_qr; }
bool        net_qr(char out[NET_QR], char ssid[NET_SSID]) { strcpy(out, "WIFI:T:WPA;S:Juniper;P:secret;;"); strcpy(ssid, s_own ? "Tape Deck k7qm" : "Juniper"); return s_own || s_qr; }
void        share_wifi(const uint8_t key[SEAL_KEY], char ssid[33], char pass[65]) { (void)key; strcpy(ssid, "Tape Deck k7qm"); strcpy(pass, "abcd-efgh-ijkm"); }
bool        group_can_scan(void) { return !s_board; }
void        group_scan(void) { s_scanned = true; }
bool        board_sd_space(uint64_t *a, uint64_t *f) { *a = 128000000000; *f = 92000000000; return true; }
uint32_t    recorder_ready_ms(void) { return 5000; }
uint16_t    recorder_tape_no(void)  { return 7; }
static int16_t s_level = -60;                                    /* 0.1 dBFS */
bool        vu_take(int16_t *d)     { *d = s_level; return true; }
static void state(deck_state_t s, td_play_state_t p) { s_state = s; ui_set_state(s); ui_set_play_state(p); run(100); }

static bool s_mix_in;
bool        app_mix_in(void)        { return s_mix_in; }
static bool s_loud;
bool        mic_clipped(void)       { const bool y = s_loud; s_loud = false; return y; }

/* ---- the player ---- */
static uint32_t s_heard, s_jump_at = QUEUE_NONE, s_jump_id;
static bool s_fx_on;
static fx_params_t s_fx;
uint32_t player_heard_ms(void)      { return s_heard; }
static uint32_t s_current = LIB_NONE;
uint32_t player_current_id(void)    { return s_current; }
__attribute__((unused)) static int s_wind;
int      player_winding(void)       { return s_wind; }
void     player_look(uint32_t at, uint32_t rows) { queue_look(at, rows); }
void     player_jump(uint32_t at, uint32_t id) { s_jump_at = at; s_jump_id = id; queue_go(at); }
void     player_set_fx(const fx_params_t *f) { s_fx_on = f != NULL; if (f) s_fx = *f; }

/* ---- a USB interface ---- */
static usb_inputs_t s_usb;
void     usb_mic_inputs(usb_inputs_t *in) { *in = s_usb; }
uint16_t usb_mic_peak(int ch, bool *clip) { *clip = ch == 1; return (uint16_t)(32767 / (1 + ch * 2)); }
bool     app_inputs(void) { return s_cfg.rec_source == REC_SRC_USB && (s_usb.channels > 1 || s_cfg.mic_to); }

/* ---- the workbench ---- */
static job_t s_jobs[JOBS_MAX];
static uint32_t s_njobs;
uint32_t   jobs_list(job_t *o, uint32_t cap) { NEED(cap >= s_njobs); memcpy(o, s_jobs, s_njobs * sizeof *o); return s_njobs; }
bool       jobs_add(const job_t *j) { NEED(s_njobs < JOBS_MAX); s_jobs[s_njobs] = *j; s_jobs[s_njobs].id = s_njobs + 1; s_njobs++; return true; }

/* ---- Bluetooth devices ---- */
static known_t s_known[KNOWN_MAX];
static int s_nknown;
int known_list(known_t o[KNOWN_MAX]) { memcpy(o, s_known, sizeof s_known); return s_nknown; }

/* ---- Wi-Fi: net_hold.c is real, so what the pages hold on to is in net_wanted() ---- */
static net_info_t s_net;
static bool s_net_saved;
void net_info(net_info_t *o) { *o = s_net; }
bool net_on(void)            { return s_net.mode != NET_PROHIBIT || s_net.wired; }
bool net_known(void)         { return s_net_saved; }
void net_holds_changed(void) {}

/* ---- radio ---- */
static radio_state_t s_radio;
static station_t s_station, s_saved[ST_SAVED], s_found[ST_FOUND];
static area_t s_area[2][ST_AREAS];
static int s_nsaved, s_nfound, s_narea[2], s_asked = -1;
static dir_state_t s_dir[4];
static dir_where_t s_where;
radio_state_t radio_state(void)     { return s_radio; }
void        radio_station(station_t *o) { *o = s_station; }
void        dir_ask(dir_list_t w)   { s_asked = (int)w; s_dir[w] = DIR_BUSY; }
dir_state_t dir_state(dir_list_t w) { return s_dir[w]; }
int         dir_count(dir_list_t w) { return w == DIR_STATIONS ? s_nfound : s_narea[w == DIR_STATES]; }
bool        dir_station(int i, station_t *o) { if (i >= s_nfound) return false; *o = s_found[i]; return true; }
bool        dir_area(dir_list_t w, int i, area_t *o) { if (i >= dir_count(w)) return false; *o = s_area[w == DIR_STATES][i]; return true; }
void        dir_where(dir_where_t *o) { *o = s_where; }
void        dir_set_where(const dir_where_t *w) { s_where = *w; }
int         saved_count(void)       { return s_nsaved; }
bool        saved_get(int i, station_t *o) { if (i >= s_nsaved) return false; *o = s_saved[i]; return true; }
int         saved_find(const station_t *s) { for (int i = 0; i < s_nsaved; i++) if (station_same(&s_saved[i], s)) return i; return -1; }

/* ---- the card ---- */
extern time_t hist_test_now;
#define NOON 1797940800                                      /* Tuesday, December 22, 2026, 12:00 */
time_t time(time_t *t) { if (t) *t = hist_test_now; return hist_test_now; }      /* the screens live on that day too, not on today */

/* a song of silence; cover: a file in covers/, or NULL */
static uint32_t put(const char *dir, const char *title, const char *artist, const char *album, const char *genre, int secs, bool part, const char *cover)
{
    char at[500], p[900];
    snprintf(at, sizeof at, "%s/%s", TD_LIB_DIR, dir);
    for (char *c = at + strlen(TD_LIB_DIR) + 1; ; c++) if (*c == '/' || !*c) { const char was = *c; *c = 0; mkdir(at, 0777); *c = was; if (!was) break; }
    rf_unique_path(p, sizeof p, at, title, "opus");
    uint8_t *jpg = NULL;
    size_t n = 0;
    if (cover) {
        char c[600];
        snprintf(c, sizeof c, "%s/%s.jpg", getenv("COVERS"), cover);
        FILE *f = fopen(c, "rb");
        NEED(f);
        jpg = malloc(400000);
        n = fread(jpg, 1, 400000, f);
        fclose(f);
    }
    const rec_tags_t g = { .title = title, .artist = artist, .album = album, .genre = genre, .partial = part, .cover_jpeg = jpg, .cover_len = n };
    const uint8_t k[5] = { 0xF8 };
    oo_writer_t *w = oo_open(p, 2, 48000, 312, &g, 0);
    NEED(w);
    for (int i = 0; i <= secs * 50; i++) oo_write_packet(w, k, sizeof k, 960);
    NEED(oo_close(w, NULL, (uint64_t)secs * 48000, NULL) == 0);
    free(jpg);
    const uint32_t id = library_add(p);
    NEED(id != LIB_NONE);
    return id;
}

static void card(void)
{
    static const struct { const char *dir, *title, *artist, *album, *genre, *cover; } k[] = {
        { "Seafoam Sister/Saltwater Tapes", "Low Tide Radio", "Seafoam Sister", "Saltwater Tapes", "Dream Pop", "ocean" },
        { "Seafoam Sister/Saltwater Tapes", "Harbour Lights", "Seafoam Sister", "Saltwater Tapes", "Dream Pop", "ocean" },
        { "Seafoam Sister/Saltwater Tapes", "Breakwater", "Seafoam Sister", "Saltwater Tapes", "Dream Pop", "ocean" },
        { "The Dial Tones/FM Summer", "Midnight Static", "The Dial Tones", "FM Summer", "Synthwave", "sunset" },
        { "The Dial Tones/FM Summer", "Porch Light Avenue in the Rain", "The Dial Tones", "FM Summer", "Synthwave", "sunset" },
        { "Björk/Vetrarnótt", "Hoppípolla", "Björk", "Vetrarnótt", "Indie", NULL },
        { "Winter Parade/Echo Park", "Analog Hearts", "Winter Parade", "Echo Park", "Indie", "grey" },
        { "Winter Parade/Echo Park", "Copper Harbour", "Winter Parade", "Echo Park", "Indie", "grey" },
    };
    mkdir(TD_ROOT, 0777); mkdir(TD_LIB_DIR, 0777); mkdir(TD_TAPE_DIR, 0777);
    library_init_at(TD_LIB_DIR, TD_ROOT "/index.bin");
    NEED(library_count() == 0);                              /* run.sh gives each test an empty folder */
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) put(k[i].dir, k[i].title, k[i].artist, k[i].album, k[i].genre, 180 + 7 * (int)i, false, k[i].cover);
    history_init(TD_ROOT);
    thumbs_init(TD_ROOT);
    labels_init(TD_ROOT "/labels.txt");
    hist_test_now = NOON;
}

/* a microphone tape with three clips; their library ids */
static void clips(uint32_t id[3])
{
    static const char *const k[] = { "2026-12-22 10.30.05", "2026-12-22 10.41.10", "2026-12-22 11.02.44" };
    for (int i = 0; i < 3; i++) {
        id[i] = put("Microphones/Tape 07", k[i], "Microphones", "Tape 07", "Field Recording", 200, false, NULL);
        char rel[200];
        snprintf(rel, sizeof rel, "../Library/Microphones/Tape 07/%s.opus", k[i]);
        rf_tape_append(TD_TAPE_DIR, 7, rel, 200, "Microphones", k[i]);
        history_recorded(k[i], "Microphones", "Tape 07", library_path(id[i], (char[LIB_PATH_MAX]){ 0 }), 200000, 0);
    }
}

static void start(void)
{
    setenv("TZ", "UTC", 1);
    card();
    NEED(ui_init() == ESP_OK);
    run(50); shot("hello");                             /* the cassette that says hello, with its cover */
    ui_show_deck();
    state(DECK_STOPPED, TD_PLAY_STOPPED);
    run(500);
}
/* the covers' task isn't there: this does its work */
bool thumbs_work(void);
static void covers(void) { while (thumbs_work()) { } run(300); }

static int done(const char *what) { printf("%s: %s\n", what, s_bad ? "FAILED" : "ok"); return s_bad != 0; }
