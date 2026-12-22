#include "ui/ui_workbench.h"
#include "ui/ui_parts.h"
#include "ui/ui_text.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "lib/library.h"
#include "play/media_read.h"
#include "play/player.h"
#include "work/jobs.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define F14 &lv_font_montserrat_14
#define F20 &lv_font_montserrat_20
#define F28 &lv_font_montserrat_28

enum { V_JOBS, V_CONVERT, V_SONGS, V_FX, V_COUNT };
enum { S_THRESHOLD, S_RATIO, S_GAIN, S_SIZE, S_TONE, S_MIX, S_COUNT };

static struct {
    lv_obj_t *scr, *title, *view[V_COUNT], *note;
    int       v;
    uint32_t  note_until;
    /* jobs */
    up_list_t jl;
    struct { lv_obj_t *title, *sub, *bar, *btn, *btn_l; } jr[UL_ROWS];
    lv_obj_t *empty, *hold, *pause, *pause_l, *clear;
    job_t    *jobs;
    uint32_t  nj;
    /* convert */
    up_list_t cl;
    struct { lv_obj_t *title, *sub, *mark; } cr[UL_ROWS];
    uint32_t *wav, nwav;
    uint8_t  *picked;                        /* by place in wav */
    uint32_t  npicked;
    lv_obj_t *cempty, *kbps_l, *del, *del_l, *go, *go_l;
    uint16_t  kbps;
    bool      del_on;
    /* songs */
    up_list_t sl;
    struct { lv_obj_t *title, *sub; } sr[UL_ROWS];
    lib_shelf_t shelf;
    lv_obj_t *letters;
    /* effects */
    uint32_t  song;
    fx_params_t fx;
    bool      hearing, to_wav;
    lv_obj_t *fx_title, *comp, *comp_l, *rev, *rev_l, *hear, *hear_l, *fmt_l, *save;
    lv_obj_t *fader[S_COUNT], *val[S_COUNT];
} w;

/* ---- between the views ---------------------------------------------------------------------------- */
static void hear(bool on)
{
    if (w.hearing == on) return;
    w.hearing = on;
    player_set_fx(on ? &w.fx : NULL);
    up_lit(w.hear, w.hear_l, on);
    ui_label(w.hear_l, on ? LV_SYMBOL_VOLUME_MAX "  EFFECTS ON" : LV_SYMBOL_PLAY "  LISTEN");
}

static void show(int v)
{
    static const char *const t[] = { "WORKBENCH", "CONVERT WAV TO OPUS", "PICK A SONG", "EFFECTS" };
    if (v != V_FX) hear(false);
    w.v = v;
    for (int i = 0; i < V_COUNT; i++) lv_obj_set_hidden(w.view[i], i != v);
    ui_label(w.title, t[v]);
}

static void on_leave(lv_event_t *e) { (void)e; hear(false); }       /* also when a key on the deck changes the screen */

static void on_back(lv_event_t *e)
{
    (void)e;
    if (w.v == V_JOBS) td_post(TD_EVT_UI_DECK, NULL, 0);
    else { show(V_JOBS); ui_workbench_refresh(); }
}

void ui_workbench_note(const char *msg)
{
    ui_label(w.note, msg);
    lv_obj_set_hidden(w.note, false);
    lv_obj_move_foreground(w.note);
    w.note_until = lv_tick_get() + 4000;
    if (!w.note_until) w.note_until = 1;
}

static void on_timer(lv_timer_t *t)
{
    (void)t;
    if (w.note_until && (int32_t)(lv_tick_get() - w.note_until) > 0) { w.note_until = 0; lv_obj_set_hidden(w.note, true); }
}

/* ---- jobs ------------------------------------------------------------------------------------------- */
static const char *file_name(const char *path) { const char *s = strrchr(path, '/'); return s ? s + 1 : path; }

static void fill_job(int r, uint32_t i)
{
    const job_t *j = &w.jobs[i];
    char t[300], s[400], what[80];
    snprintf(t, sizeof t, "%s", file_name(j->state == JOB_DONE && j->dst[0] ? j->dst : j->src));
    if (j->kind == JOB_CONVERT) snprintf(what, sizeof what, "Convert to Opus %u%s", (unsigned)j->kbps, j->delete_source ? ", then delete the WAV" : "");
    else snprintf(what, sizeof what, "Effects: %s%s%s", j->fx.comp ? "compressor" : "", j->fx.comp && j->fx.reverb ? " + " : "", j->fx.reverb ? "reverb" : "");
    static const char *const err[] = { [RN_ERR_READ] = "the file can't be read", [RN_ERR_WRITE] = "the card is full, or can't be written", [RN_ERR_CODEC] = "a codec error", [RN_ERR_MEM] = "not enough memory" };
    switch (j->state) {
    case JOB_RUNNING: snprintf(s, sizeof s, "%s  \xE2\x80\xA2  %u%%", what, j->permille / 10u); break;
    case JOB_DONE:    snprintf(s, sizeof s, "%s  \xE2\x80\xA2  Done%s", what, j->kind != JOB_CONVERT ? "" : j->source_deleted ? ", WAV deleted" : j->delete_source ? ", but the WAV couldn't be deleted" : ", WAV kept"); break;
    case JOB_FAILED:  snprintf(s, sizeof s, "Failed: %s", j->error >= RN_ERR_READ && j->error <= RN_ERR_MEM ? err[j->error] : "unknown error"); break;
    default:          snprintf(s, sizeof s, "%s  \xE2\x80\xA2  Waiting", what); break;
    }
    ui_label(w.jr[r].title, t);
    ui_label(w.jr[r].sub, s);
    lv_obj_set_style_text_color(w.jr[r].sub, j->state == JOB_FAILED ? C_RED : j->state == JOB_RUNNING ? C_AMBER : C_MUTED, 0);
    ui_label(w.jr[r].btn_l, j->state == JOB_FAILED ? LV_SYMBOL_REFRESH "  RETRY" : j->state == JOB_DONE ? LV_SYMBOL_OK "  CLEAR" : LV_SYMBOL_CLOSE "  CANCEL");
    lv_obj_set_width(w.jr[r].bar, j->state == JOB_RUNNING && j->permille ? 6 + j->permille * 772 / 1000 : 1);
    lv_obj_set_hidden(w.jr[r].bar, j->state != JOB_RUNNING);
}

static void on_job(lv_event_t *e)
{
    uint32_t i = w.jl.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= w.nj) return;
    if (w.jobs[i].state == JOB_FAILED) jobs_retry(w.jobs[i].id);
    else jobs_cancel(w.jobs[i].id);
}

static void on_pause(lv_event_t *e) { (void)e; jobs_pause(!jobs_paused()); }
static void on_clear(lv_event_t *e) { (void)e; jobs_clear_done(); }

void ui_workbench_refresh(void)
{
    if (!w.scr || w.v != V_JOBS || !w.jobs) return;
    w.nj = jobs_list(w.jobs, JOBS_MAX);
    up_list_set(&w.jl, w.nj);
    lv_obj_set_hidden(w.empty, w.nj != 0);
    bool work = false, done = false;
    for (uint32_t i = 0; i < w.nj; i++) { if (w.jobs[i].state <= JOB_RUNNING) work = true; if (w.jobs[i].state == JOB_DONE) done = true; }
    static const char *const why[] = { "", "Paused", "Waiting until the recording is over", "Making way for playback" };
    ui_label(w.hold, jobs_paused() ? why[HOLD_PAUSED] : work ? why[jobs_hold()] : "");
    ui_label(w.pause_l, jobs_paused() ? LV_SYMBOL_PLAY "  RESUME" : LV_SYMBOL_PAUSE "  PAUSE");
    up_lit(w.pause, w.pause_l, jobs_paused());
    lv_obj_set_hidden(w.pause, !work && !jobs_paused());
    lv_obj_set_hidden(w.clear, !done);
}

/* ---- convert ------------------------------------------------------------------------------------------ */
static void go_text(void)
{
    char s[40];
    snprintf(s, sizeof s, w.npicked ? LV_SYMBOL_RIGHT "  CONVERT %u" : "PICK RECORDINGS", (unsigned)w.npicked);
    ui_label(w.go_l, s);
    lv_obj_set_state(w.go, LV_STATE_DISABLED, !w.npicked);
    snprintf(s, sizeof s, "OPUS %u", w.kbps);
    ui_label(w.kbps_l, s);
    ui_label(w.del_l, w.del_on ? LV_SYMBOL_TRASH "  DELETE WAV WHEN DONE" : LV_SYMBOL_SAVE "  KEEP THE WAV");
    up_lit(w.del, w.del_l, w.del_on);
}

static void about(uint32_t id, char *s, size_t n, bool artist)
{
    lib_track_t *t = malloc(sizeof *t);
    s[0] = 0;
    if (t && library_get(id, t)) {
        unsigned sec = t->duration_ms / 1000;
        if (artist) snprintf(s, n, "%s  \xE2\x80\xA2  %u:%02u", t->artist, sec / 60, sec % 60);
        else snprintf(s, n, "%s  \xE2\x80\xA2  %u:%02u  \xE2\x80\xA2  %.1f MB", t->album, sec / 60, sec % 60, (double)t->size / 1e6);
    }
    free(t);
}

static void fill_wav(int r, uint32_t i)
{
    char s[220];
    about(w.wav[i], s, sizeof s, false);
    ui_label(w.cr[r].title, library_text(w.wav[i], LIB_TITLE));
    ui_label(w.cr[r].sub, s);
    ui_label(w.cr[r].mark, w.picked[i] ? LV_SYMBOL_OK : "");
    lv_obj_set_style_border_color(w.cl.row[r], w.picked[i] ? C_AMBER : C_ROW, 0);
}

static void on_wav(lv_event_t *e)
{
    int r = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t i = w.cl.at[r];
    if (i >= w.nwav) return;
    w.picked[i] = !w.picked[i];
    if (w.picked[i]) w.npicked++; else w.npicked--;
    fill_wav(r, i);
    go_text();
}

static void on_all(lv_event_t *e)
{
    (void)e;
    bool on = w.npicked < w.nwav;
    if (w.nwav) memset(w.picked, on, w.nwav);
    w.npicked = on ? w.nwav : 0;
    up_list_set(&w.cl, w.nwav);
    go_text();
}

static void on_kbps(lv_event_t *e)
{
    (void)e;
    static const uint16_t k[] = { 96, 128, 160, 192, 256 };
    int i = 0;
    while (i < 4 && k[i] != w.kbps) i++;
    w.kbps = k[(i + 1) % 5];
    go_text();
}

static void on_del(lv_event_t *e) { (void)e; w.del_on = !w.del_on; go_text(); }

static void on_convert(lv_event_t *e)
{
    (void)e;
    static job_t j;
    uint32_t n = 0, no = 0;
    uint32_t room = JOBS_MAX;
    for (uint32_t i = 0; i < w.nj; i++) if (w.jobs[i].state != JOB_DONE) room--;
    for (uint32_t i = 0; i < w.nwav; i++) {
        if (!w.picked[i]) continue;
        if (n >= room) { no++; continue; }
        j = (job_t){ .kind = JOB_CONVERT, .kbps = w.kbps, .delete_source = w.del_on };
        snprintf(j.src, sizeof j.src, "%s", library_text(w.wav[i], LIB_PATH));
        if (jobs_add(&j)) n++; else no++;
    }
    show(V_JOBS);
    ui_workbench_refresh();
    char s[100];
    if (no) snprintf(s, sizeof s, "%u added; no room for %u more until some are done", (unsigned)n, (unsigned)no);
    else snprintf(s, sizeof s, "%u added: they convert in the background", (unsigned)n);
    ui_workbench_note(s);
}

static void on_open_convert(lv_event_t *e)
{
    (void)e;
    free(w.wav);
    free(w.picked);
    w.nwav = library_of_format(MF_WAV, &w.wav);
    w.picked = calloc(w.nwav ? w.nwav : 1, 1);
    if (!w.picked) w.nwav = 0;
    w.npicked = 0;
    up_list_set(&w.cl, w.nwav);
    up_list_to(&w.cl, 0);
    lv_obj_set_hidden(w.cempty, w.nwav != 0);
    go_text();
    show(V_CONVERT);
}

/* ---- songs --------------------------------------------------------------------------------------------- */
static void fill_song(int r, uint32_t i)
{
    char s[220];
    about(w.shelf.ids[i], s, sizeof s, true);
    ui_label(w.sr[r].title, library_text(w.shelf.ids[i], LIB_TITLE));
    ui_label(w.sr[r].sub, s);
}

static void fx_show(void);
static void on_song(lv_event_t *e)
{
    uint32_t i = w.sl.at[(int)(intptr_t)lv_event_get_user_data(e)];
    if (i >= w.shelf.n) return;
    w.song = w.shelf.ids[i];
    fx_show();
}

static void on_letters(lv_event_t *e)
{
    (void)e;
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(w.letters, &a);
    int k = (p.y - a.y1) * 27 / (a.y2 - a.y1 + 1);
    if (w.shelf.n) up_list_to(&w.sl, library_shelf_letter(&w.shelf, k <= 0 ? '#' : (char)('A' + (k > 26 ? 26 : k) - 1)));
}

static void on_pick_song(lv_event_t *e)
{
    (void)e;
    library_shelf_free(&w.shelf);
    memset(&w.shelf, 0, sizeof w.shelf);
    if (!library_shelf(LIB_BY_SONG, NULL, 0, &w.shelf)) w.shelf.n = 0;
    up_list_set(&w.sl, w.shelf.n);
    up_list_to(&w.sl, 0);
    show(V_SONGS);
    if (!w.shelf.n) ui_workbench_note("No songs yet");
}

/* ---- effects --------------------------------------------------------------------------------------------- */
static void fx_values(void)
{
    char s[16];
    snprintf(s, sizeof s, "%d dB", w.fx.threshold); ui_label(w.val[S_THRESHOLD], s);
    snprintf(s, sizeof s, "%u : 1", w.fx.ratio); ui_label(w.val[S_RATIO], s);
    snprintf(s, sizeof s, "+%u dB", w.fx.gain); ui_label(w.val[S_GAIN], s);
    snprintf(s, sizeof s, "%u", w.fx.size); ui_label(w.val[S_SIZE], s);
    snprintf(s, sizeof s, "%u", w.fx.tone); ui_label(w.val[S_TONE], s);
    snprintf(s, sizeof s, "%u%%", w.fx.mix); ui_label(w.val[S_MIX], s);
    ui_label(w.comp_l, w.fx.comp ? "ON" : "OFF");
    ui_label(w.rev_l, w.fx.reverb ? "ON" : "OFF");
    up_lit(w.comp, w.comp_l, w.fx.comp);
    up_lit(w.rev, w.rev_l, w.fx.reverb);
    ui_label(w.fmt_l, w.to_wav ? "SAVE AS WAV" : "SAVE AS OPUS");
    lv_obj_set_state(w.save, LV_STATE_DISABLED, !w.fx.comp && !w.fx.reverb);
}

static void fx_show(void)
{
    char s[300];
    snprintf(s, sizeof s, "%s  \xE2\x80\xA2  %s", library_text(w.song, LIB_TITLE), library_text(w.song, LIB_ARTIST));
    ui_label(w.fx_title, s);
    fx_values();
    show(V_FX);
}

static void on_open_fx(lv_event_t *e)
{
    uint32_t id = player_current_id();                       /* what's playing, or the last one worked on */
    if (id != LIB_NONE) w.song = id;
    if (w.song == LIB_NONE || library_pos_of(w.song) == LIB_NONE) on_pick_song(e);
    else fx_show();
}

static void on_fader(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)lv_slider_get_value(w.fader[k]);
    switch (k) {
    case S_THRESHOLD: w.fx.threshold = (int8_t)v; break;
    case S_RATIO:     w.fx.ratio = (uint8_t)v; break;
    case S_GAIN:      w.fx.gain = (uint8_t)v; break;
    case S_SIZE:      w.fx.size = (uint8_t)v; break;
    case S_TONE:      w.fx.tone = (uint8_t)v; break;
    default:          w.fx.mix = (uint8_t)v; break;
    }
    fx_values();
    if (w.hearing) player_set_fx(&w.fx);
}

static void on_switch(lv_event_t *e)
{
    if (lv_event_get_user_data(e)) w.fx.reverb = !w.fx.reverb; else w.fx.comp = !w.fx.comp;
    fx_values();
    if (w.hearing) player_set_fx(&w.fx);
}

static void on_hear(lv_event_t *e)
{
    (void)e;
    hear(!w.hearing);                                        /* off: the same song without, to compare */
    td_fx_req_t r = { .id = w.song };
    if (w.hearing) td_post(TD_EVT_UI_FX, &r, sizeof r);
}

static void on_fmt(lv_event_t *e) { (void)e; w.to_wav = !w.to_wav; fx_values(); }

static void on_save(lv_event_t *e)
{
    (void)e;
    static job_t j;
    j = (job_t){ .kind = JOB_EFFECTS, .kbps = app_settings()->opus_bitrate_kbps, .to_wav = w.to_wav, .fx = w.fx };
    snprintf(j.src, sizeof j.src, "%s", library_text(w.song, LIB_PATH));
    ui_workbench_note(jobs_add(&j) ? "Added: it is saved as a new song, the original stays" : "The workbench is full: clear some jobs first");
}

/* ---- build ------------------------------------------------------------------------------------------------- */
static void row_texts(lv_obj_t *row, int width, lv_obj_t **title, lv_obj_t **sub)
{
    *title = up_text(row, 14, 5, width, F20, C_TEXT, "");
    *sub = up_text(row, 14, 31, width, F14, C_MUTED, "");
}

static lv_obj_t *mk_view(int i)
{
    return w.view[i] = up_box(w.scr, 0, 48, 800, 432, C_FACE, 0);
}

static void group(lv_obj_t *p, int x, const char *name, const char *hint, lv_obj_t **sw, lv_obj_t **sw_l, void *which, int first, const char *const names[3])
{
    static const int16_t lo[S_COUNT] = { -50, 1, 0, 0, 0, 0 }, hi[S_COUNT] = { 0, 20, 24, 100, 100, 100 };
    lv_obj_t *g = up_box(p, x, 52, 384, 300, C_ROW, 8);
    up_text(g, 16, 12, 0, F20, C_TEXT, name);
    up_text(g, 16, 38, 0, F14, C_MUTED, hint);
    *sw = up_button(g, 296, 12, 74, 36, "", sw_l, on_switch, which);
    for (int i = 0; i < 3; i++) {
        int k = first + i, y = 84 + i * 72;
        up_text(g, 16, y, 0, F14, C_TEXT, names[i]);
        w.val[k] = up_text(g, 268, y, 100, F14, C_AMBER, "");
        lv_obj_set_style_text_align(w.val[k], LV_TEXT_ALIGN_RIGHT, 0);
        w.fader[k] = up_fader(g, 28, y + 34, 328, lo[k], hi[k], on_fader, (void *)(intptr_t)k);
    }
}

lv_obj_t *ui_workbench_create(void)
{
    w.fx = (fx_params_t)FX_DEFAULTS;
    w.song = LIB_NONE;
    w.kbps = 160;
    w.jobs = heap_caps_malloc(JOBS_MAX * sizeof *w.jobs, MALLOC_CAP_SPIRAM);
    w.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(w.scr, C_FACE, 0);
    lv_obj_set_scrollable(w.scr, false);
    lv_obj_add_event_cb(w.scr, on_leave, LV_EVENT_SCREEN_UNLOAD_START, NULL);
    lv_obj_t *bar = up_box(w.scr, 0, 0, 800, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    w.title = up_text(bar, 132, 12, 400, F20, C_TEXT, "WORKBENCH");

    /* jobs */
    lv_obj_t *v = mk_view(V_JOBS);
    up_button(v, 8, 8, 250, 52, LV_SYMBOL_AUDIO "  CONVERT WAV TO OPUS", NULL, on_open_convert, NULL);
    up_button(v, 266, 8, 250, 52, LV_SYMBOL_EDIT "  ADD EFFECTS TO A SONG", NULL, on_open_fx, NULL);
    w.pause = up_button(v, 524, 8, 130, 52, "", &w.pause_l, on_pause, NULL);
    w.clear = up_button(v, 662, 8, 130, 52, LV_SYMBOL_OK "  CLEAR DONE", NULL, on_clear, NULL);
    w.hold = up_text(v, 16, 68, 768, F14, C_AMBER, "");
    up_list_init(&w.jl, v, 8, 92, 784, 340, 64, fill_job);
    for (int i = 0; i < UL_ROWS; i++) {
        row_texts(w.jl.row[i], 630, &w.jr[i].title, &w.jr[i].sub);
        w.jr[i].btn = up_button(w.jl.row[i], 660, 9, 112, 38, "", &w.jr[i].btn_l, on_job, (void *)(intptr_t)i);
        w.jr[i].bar = up_box(w.jl.row[i], 3, 53, 1, 3, C_AMBER, 1);
    }
    w.empty = up_text(v, 60, 190, 0, F20, C_MUTED, "Nothing on the bench.\n\nJobs run in the background while you listen,\nand wait while you record.");
    lv_obj_set_width(w.empty, 680);
    lv_obj_set_style_text_align(w.empty, LV_TEXT_ALIGN_CENTER, 0);

    /* convert */
    v = mk_view(V_CONVERT);
    up_list_init(&w.cl, v, 8, 8, 784, 360, 62, fill_wav);
    for (int i = 0; i < UL_ROWS; i++) {
        lv_obj_t *r = w.cl.row[i];
        row_texts(r, 680, &w.cr[i].title, &w.cr[i].sub);
        w.cr[i].mark = up_text(r, 736, 16, 0, F20, C_AMBER, "");
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, on_wav, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    w.cempty = up_text(v, 60, 140, 0, F20, C_MUTED, "No WAV files in the library.\n\nMicrophones can record to WAV: see Settings.");
    lv_obj_set_width(w.cempty, 680);
    lv_obj_set_style_text_align(w.cempty, LV_TEXT_ALIGN_CENTER, 0);
    up_button(v, 8, 380, 110, 44, "ALL / NONE", NULL, on_all, NULL);
    up_button(v, 126, 380, 110, 44, "", &w.kbps_l, on_kbps, NULL);
    w.del = up_button(v, 244, 380, 260, 44, "", &w.del_l, on_del, NULL);
    w.go = up_button(v, 572, 380, 220, 44, "", &w.go_l, on_convert, NULL);

    /* songs */
    v = mk_view(V_SONGS);
    up_list_init(&w.sl, v, 8, 8, 744, 416, 62, fill_song);
    for (int i = 0; i < UL_ROWS; i++) {
        row_texts(w.sl.row[i], 710, &w.sr[i].title, &w.sr[i].sub);
        lv_obj_set_clickable(w.sl.row[i], true);
        lv_obj_set_style_bg_color(w.sl.row[i], C_LINE, LV_STATE_PRESSED);
        lv_obj_add_event_cb(w.sl.row[i], on_song, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    w.letters = up_box(v, 760, 0, 40, 432, C_BAR, 0);
    lv_obj_set_clickable(w.letters, true);
    lv_obj_add_event_cb(w.letters, on_letters, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(w.letters, on_letters, LV_EVENT_PRESSING, NULL);
    for (int i = 0; i < 27; i++) {
        const char t[2] = { i ? (char)('A' + i - 1) : '#', 0 };
        lv_obj_t *l = up_text(w.letters, 0, i * 16, 40, F14, C_AMBER, t);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }

    /* effects */
    static const char *const cn[3] = { "Hold back sound above", "How firmly", "Then turn up by" }, *const rn[3] = { "Room size", "Tone, dark to bright", "How much" };
    v = mk_view(V_FX);
    w.fx_title = up_text(v, 16, 14, 580, F20, C_AMBER, "");
    up_button(v, 632, 8, 160, 36, "ANOTHER SONG", NULL, on_pick_song, NULL);
    group(v, 8, "COMPRESSOR", "Evens out loud and quiet", &w.comp, &w.comp_l, (void *)0, S_THRESHOLD, cn);
    group(v, 408, "REVERB", "Puts it in a room", &w.rev, &w.rev_l, (void *)1, S_SIZE, rn);
    w.hear = up_button(v, 8, 366, 220, 56, LV_SYMBOL_PLAY "  LISTEN", &w.hear_l, on_hear, NULL);
    up_button(v, 408, 366, 150, 56, "", &w.fmt_l, on_fmt, NULL);
    w.save = up_button(v, 566, 366, 226, 56, LV_SYMBOL_SAVE "  SAVE AS A NEW SONG", NULL, on_save, NULL);
    const int32_t init[S_COUNT] = { w.fx.threshold, w.fx.ratio, w.fx.gain, w.fx.size, w.fx.tone, w.fx.mix };
    for (int i = 0; i < S_COUNT; i++) lv_slider_set_value(w.fader[i], init[i], LV_ANIM_OFF);

    w.note = up_text(w.scr, 120, 424, 560, F20, C_FACE, "");
    lv_obj_set_height(w.note, 40);
    lv_obj_set_style_bg_color(w.note, C_AMBER, 0);
    lv_obj_set_style_bg_opa(w.note, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(w.note, 6, 0);
    lv_obj_set_style_pad_top(w.note, 8, 0);
    lv_obj_set_style_text_align(w.note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_hidden(w.note, true);
    show(V_JOBS);
    lv_timer_create(on_timer, 250, NULL);
    return w.scr;
}

void ui_workbench_open(void)
{
    show(V_JOBS);
    ui_workbench_refresh();
}
