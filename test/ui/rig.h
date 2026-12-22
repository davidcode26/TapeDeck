#pragma once
/*
 * The deck's real screen code on a computer: a pretended display, finger, clock and queue of songs. Time only passes in
 * run(), so nothing depends on how fast the computer is. ui.c and ui_case.c are included, not linked, because the
 * checks look at what is inside them.
 */
#include "ui/ui_case.c"
#undef F14
#undef F20
#include "ui/ui.c"
#include <stdio.h>
#include <stdlib.h>

#define W 800
#define H 480

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)
#define NEED(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

/* ---- display, clock, finger ---- */
static uint16_t s_px[W * H];
static uint32_t s_now;
static lv_point_t s_at;
static bool s_down;

static void     flush(lv_display_t *d, const lv_area_t *a, uint8_t *m) { (void)a; (void)m; lv_display_flush_ready(d); }
static uint32_t tick(void) { return s_now; }
static void     finger(lv_indev_t *i, lv_indev_data_t *d) { (void)i; d->point = s_at; d->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }

esp_err_t board_display_start(void)
{
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, s_px, NULL, sizeof s_px, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *i = lv_indev_create();
    lv_indev_set_type(i, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(i, finger);
    return ESP_OK;
}

static void run(int ms) { for (; ms > 0; ms -= 10) { s_now += 10; lv_timer_handler(); } }

static void down(int x, int y) { s_at = (lv_point_t){ x, y }; s_down = true; run(40); }
static void up(void)           { s_down = false; run(60); }
static void tap(int x, int y)  { down(x, y); up(); }
static void drag(int x, int y, int ms)
{
    const lv_point_t from = s_at;
    const int n = ms / 10;
    for (int i = 1; i <= n; i++) { s_at.x = from.x + (x - from.x) * i / n; s_at.y = from.y + (y - from.y) * i / n; run(10); }
}
static void tap_on(lv_obj_t *o)
{
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

/* a picture of the screen, for run.sh to make a .png of */
static void shot(const char *name)
{
    char p[99];
    lv_refr_now(NULL);
    snprintf(p, sizeof p, "%s.ppm", name);
    FILE *f = fopen(p, "wb");
    NEED(f);
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        const uint16_t c = s_px[i];
        const uint8_t rgb[3] = { (uint8_t)((c >> 11) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* ---- the songs, and what the screen asks of the rest of the deck ---- */
static const struct { const char *title, *artist, *album, *cover; } k_song[] = {
    { "Low Tide Radio", "Seafoam Sister", "Saltwater Tapes", "ocean" },
    { "Midnight Static", "The Dial Tones", "FM Summer", "sunset" },
    { "Neon Glass", "Neon Arcade", "Neon Glass", "small_200" },
    { "The Extraordinarily Long Song Title That Goes On (Remastered)", "Björk & The Philharmonic Orchestra of Reykjavík", "Everything We Ever Recorded, Volume Two", "grey" },
    { "No Cover At All", "Nobody", "Nothing", NULL },
    { "Wide", "Video Rip", "Internet", "wide" },
    { "Middle", "Three Fifty", "Pixels", "middle_350" },
};
#define SONGS ((uint32_t)(sizeof k_song / sizeof *k_song))
static uint32_t s_song, s_jump_to;
static int s_keys[32], s_jumps, s_posted[256];

bool        library_has(uint32_t id) { return id < SONGS; }
bool        library_served(uint32_t id) { (void)id; return false; }
const char *library_text(uint32_t id, lib_text_t w) { return id >= SONGS ? "" : w == LIB_TITLE ? k_song[id].title : w == LIB_ARTIST ? k_song[id].artist : k_song[id].album; }
uint32_t    queue_pos(void) { return s_song; }
uint32_t    queue_id(uint32_t p) { return p < SONGS ? p : QUEUE_NONE; }
uint32_t    queue_next(uint8_t repeat, bool user) { (void)repeat; (void)user; return s_song + 1 < SONGS ? s_song + 1 : QUEUE_NONE; }
bool        queue_ahead(uint32_t n, uint32_t *at, uint32_t *id) { *at = *id = s_song + 1 + n; return *at < SONGS; }
void        queue_view(uint8_t repeat, queue_view_t *v) { v->len = SONGS; v->pos = s_song; v->ahead = SONGS - 1 - s_song; v->next = queue_next(repeat, false); }
void        player_jump(uint32_t at, uint32_t id) { (void)id; s_jumps++; s_jump_to = at; }
void        td_key(td_key_t k, bool held) { (void)held; s_keys[k]++; }
esp_err_t   td_post(td_event_id_t id, const void *d, size_t n) { (void)d; (void)n; if ((unsigned)id < 256) s_posted[id]++; return ESP_OK; }
bool        board_battery_read(board_battery_t *b) { memset(b, 0, sizeof *b); b->percent = 84; return true; }
deck_settings_t *app_settings(void) { static deck_settings_t s; return &s; }

static uint8_t *cover_file(const char *name, size_t *n)        /* malloc'd */
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s.jpg", getenv("COVERS"), name);
    FILE *f = fopen(p, "rb");
    NEED(f);
    uint8_t *b = malloc(400000);
    *n = fread(b, 1, 400000, f);
    fclose(f);
    return b;
}

static void art(const char *name)
{
    size_t n = 0;
    uint8_t *b = name ? cover_file(name, &n) : NULL;
    ui_set_art(b, n);                                    /* takes it */
}

static void now_playing(const char *title, const char *artist, const char *album)
{
    td_now_playing_t np = { .id = s_song, .queue_pos = s_song, .queue_len = SONGS, .duration_ms = 232000 };
    snprintf(np.title, sizeof np.title, "%s", title);
    snprintf(np.artist, sizeof np.artist, "%s", artist);
    snprintf(np.album, sizeof np.album, "%s", album);
    snprintf(np.route, sizeof np.route, "AAC");
    ui_set_now_playing(&np);
}

static void play(uint32_t i, bool with_cover)
{
    s_song = i;
    now_playing(k_song[i].title, k_song[i].artist, k_song[i].album);
    if (with_cover) art(k_song[i].cover);
}

static void deck(deck_state_t s, td_play_state_t p) { ui_set_state(s); ui_set_play_state(p); }

static void start(void)
{
    NEED(ui_init() == ESP_OK);
    ui_show_deck();
    deck(DECK_PLAYING, TD_PLAY_PLAYING);
    play(0, true);
    ui_set_play_pos(134000);
    run(500);
}
